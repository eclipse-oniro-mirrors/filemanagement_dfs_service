/*
 * Copyright (c) 2026 Huawei Device Co., Ltd.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "path_guard.h"

#include <cerrno>
#include <cstdlib>
#include <regex>
#include <unistd.h>
#include <utility>

#include "utils_log.h"

#undef LOG_DOMAIN
#undef LOG_TAG
#define LOG_DOMAIN 0xD00430B
#define LOG_TAG "distributedfile_daemon"

namespace OHOS {
namespace Storage {
namespace DistributedFile {
namespace PathGuard {
namespace {
constexpr int MAX_DECODE_ROUNDS = 3;
constexpr char PATH_SEPARATOR = '/';
constexpr int HEX_RADIX = 16;           /* 十六进制基数 */
constexpr int HEX_ALPHA_OFFSET = 10;    /* 'a'-'f'/'A'-'F' 相对 '0'-'9' 的数值偏移 */
constexpr size_t PERCENT_HEX_LEN = 2;   /* %HH 转义中十六进制字符个数 */
constexpr size_t TRAVERSAL_MARK_LEN = 2; /* ".." 穿越组件长度 */
constexpr size_t UTF8_2B_SEQ_LEN = 2;   /* UTF-8 两字节序列长度 */
constexpr size_t UTF8_3B_SEQ_LEN = 3;   /* UTF-8 三字节序列长度 */
constexpr size_t UTF8_4B_SEQ_LEN = 4;   /* UTF-8 四字节序列长度 */

bool IsHexDigit(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

int HexValue(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + HEX_ALPHA_OFFSET;
    }
    return c - 'A' + HEX_ALPHA_OFFSET;
}

bool IsCtrlChar(char c)
{
    return (c >= 0x01 && c <= 0x1F) || c == 0x7F;
}

/* 单轮 %HH 解码；返回本轮是否发生了解码 */
bool PercentDecodeOnce(const std::string &in, std::string &out)
{
    out.clear();
    out.reserve(in.size());
    bool changed = false;
    size_t i = 0;
    while (i < in.size()) {
        if (in[i] == '%' && i + PERCENT_HEX_LEN < in.size() &&
            IsHexDigit(in[i + 1]) && IsHexDigit(in[i + PERCENT_HEX_LEN])) {
            out.push_back(
                static_cast<char>(HexValue(in[i + 1]) * HEX_RADIX + HexValue(in[i + PERCENT_HEX_LEN])));
            i += PERCENT_HEX_LEN + 1;
            changed = true;
        } else {
            out.push_back(in[i]);
            ++i;
        }
    }
    return changed;
}

/* 续字节判定（10xxxxxx） */
bool IsContByte(char c)
{
    unsigned char b = static_cast<unsigned char>(c);
    return b >= 0x80 && b <= 0xBF;
}

/* lead 字节规则：首续字节的合法区间收紧用于拒绝 overlong/代理区/超上限 */
struct Utf8LeadRule {
    unsigned char leadLo;
    unsigned char leadHi;
    size_t seqLen;
    unsigned char firstLo;
    unsigned char firstHi;
};
constexpr Utf8LeadRule UTF8_LEAD_RULES[] = {
    { 0xC2, 0xDF, UTF8_2B_SEQ_LEN, 0x80, 0xBF }, /* C0/C1 为 overlong，直接排除 */
    { 0xE0, 0xE0, UTF8_3B_SEQ_LEN, 0xA0, 0xBF }, /* E0 80..9F 为 overlong */
    { 0xE1, 0xEC, UTF8_3B_SEQ_LEN, 0x80, 0xBF },
    { 0xEE, 0xEF, UTF8_3B_SEQ_LEN, 0x80, 0xBF },
    { 0xED, 0xED, UTF8_3B_SEQ_LEN, 0x80, 0x9F }, /* ED A0..BF 为代理区 */
    { 0xF0, 0xF0, UTF8_4B_SEQ_LEN, 0x90, 0xBF }, /* F0 80..8F 为 overlong */
    { 0xF1, 0xF3, UTF8_4B_SEQ_LEN, 0x80, 0xBF },
    { 0xF4, 0xF4, UTF8_4B_SEQ_LEN, 0x80, 0x8F }, /* F4 90+ 超 U+10FFFF */
};

/* 在 lead 字节规则表中匹配并校验序列首部（剩余长度 + 首续字节区间），返回序列长度，非法返回 0 */
size_t MatchUtf8LeadRule(unsigned char c, const std::string &s, size_t i)
{
    for (const auto &rule : UTF8_LEAD_RULES) {
        if (c >= rule.leadLo && c <= rule.leadHi) {
            if (s.size() - i < rule.seqLen) {
                return 0;
            }
            unsigned char first = static_cast<unsigned char>(s[i + 1]);
            if (first < rule.firstLo || first > rule.firstHi) {
                return 0;
            }
            return rule.seqLen;
        }
    }
    return 0;
}

/* 最终字节序 UTF-8 严格校验：lead 字节 + 首续字节区间 + 其余续字节形态，
 * 拒绝 overlong/代理区/超上限（%e0%80%ae、%ed%a0%80、%f4%90 80 80 等均被拦截） */
bool IsValidUtf8(const std::string &s)
{
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            ++i;
            continue;
        }
        size_t seqLen = MatchUtf8LeadRule(c, s, i);
        if (seqLen == 0) {
            return false;
        }
        /* 首续字节已由规则表区间校验，此处仅校验其余续字节形态 */
        for (size_t k = 2; k < seqLen; ++k) {
            if (!IsContByte(s[i + k])) {
                return false;
            }
        }
        i += seqLen;
    }
    return true;
}

/* 基础形态检查 + 组件级穿越扫描：任一完整组件为 ".." 即拒绝 */
PathIssue ScanPathComponents(const std::string &s, const PathPolicy &policy)
{
    if (s.empty()) {
        return PathIssue::EMPTY;
    }
    /* PATH_MAX 语义：含结尾 NUL，长度达到 PATH_MAX 即非法，用 >= */
    if (s.size() >= policy.maxLen) {
        return PathIssue::TOO_LONG;
    }
    if (s.find('\0') != std::string::npos) {
        return PathIssue::NUL_EMBEDDED;
    }
    for (char c : s) {
        if (IsCtrlChar(c)) {
            return PathIssue::CTRL_CHAR;
        }
    }
    /* 穿越扫描前置：穿越是最具体、最危险的原因码，优先于绝对性等形态问题上报 */
    bool hasBackslash = s.find('\\') != std::string::npos;
    if (hasBackslash && !policy.allowBackslash) {
        return PathIssue::BACKSLASH;
    }
    /* 策略允许反斜杠时，反斜杠同时按分隔符参与切分，保证 ..\ 形态仍被拦截 */
    auto isSep = [policy](char c) { return c == PATH_SEPARATOR || (policy.allowBackslash && c == '\\'); };
    size_t start = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || isSep(s[i])) {
            size_t len = i - start;
            if (len == TRAVERSAL_MARK_LEN && s[start] == '.' && s[start + 1] == '.') {
                return PathIssue::TRAVERSAL;
            }
            start = i + 1;
        }
    }
    if (policy.requireAbsolute && s.front() != PATH_SEPARATOR) {
        return PathIssue::NOT_ABSOLUTE;
    }
    if (policy.forbidLeadingSeparator && s.front() == PATH_SEPARATOR) {
        return PathIssue::ABSOLUTE_ENTRY;
    }
    return PathIssue::OK;
}

/* 单组件形态检查：不允许任何分隔符，拒绝 ".." 与 "."（仅安全校验，不做业务有效性白名单） */
PathIssue ScanComponent(const std::string &s, const PathPolicy &policy)
{
    if (s.empty()) {
        return PathIssue::EMPTY;
    }
    /* NAME_MAX 语义：恰好 255 的组件名合法，用 > */
    if (s.size() > policy.maxLen) {
        return PathIssue::TOO_LONG;
    }
    if (s.find('\0') != std::string::npos) {
        return PathIssue::NUL_EMBEDDED;
    }
    for (char c : s) {
        if (IsCtrlChar(c)) {
            return PathIssue::CTRL_CHAR;
        }
    }
    if (s.find(PATH_SEPARATOR) != std::string::npos) {
        return PathIssue::INVALID_COMPONENT;
    }
    if (!policy.allowBackslash && s.find('\\') != std::string::npos) {
        return PathIssue::BACKSLASH;
    }
    if (s == "..") {
        return PathIssue::TRAVERSAL;
    }
    if (s == ".") {
        return PathIssue::INVALID_COMPONENT;
    }
    return PathIssue::OK;
}

/* 解码迭代：每轮解码后重跑词法检查，任一轮出现穿越即拒绝；多轮仍变形视为持续编码攻击 */
PathIssue CheckWithDecodeRounds(const std::string &input, const PathPolicy &policy,
                                PathIssue (*lexical)(const std::string &, const PathPolicy &))
{
    if (!policy.uriDecodeAware || input.find('%') == std::string::npos) {
        if (policy.requireUtf8 && !IsValidUtf8(input)) {
            return PathIssue::INVALID_UTF8;
        }
        return PathIssue::OK;
    }
    std::string cur = input;
    for (int round = 0; round < MAX_DECODE_ROUNDS; ++round) {
        std::string decoded;
        if (!PercentDecodeOnce(cur, decoded)) {
            break;
        }
        PathIssue roundIssue = lexical(decoded, policy);
        if (roundIssue != PathIssue::OK) {
            return (roundIssue == PathIssue::TRAVERSAL) ? PathIssue::ENCODED_TRAVERSAL : roundIssue;
        }
        cur = std::move(decoded);
    }
    std::string probe;
    if (PercentDecodeOnce(cur, probe)) {
        return PathIssue::PERSISTENT_ENCODING;
    }
    if (policy.requireUtf8 && !IsValidUtf8(cur)) {
        return PathIssue::INVALID_UTF8;
    }
    return PathIssue::OK;
}

void LogReject(PathIssue issue)
{
    LOGE("PathGuard reject, issue: %{public}s", IssueName(issue));
}

/* 根包含判定：path == root 或 path 以 root + '/' 开头，杜绝前缀混淆；
 * root == "/" 时任意绝对路径均位于根内 */
bool IsUnderRoot(const std::string &root, const std::string &path)
{
    if (path == root) {
        return true;
    }
    if (root.size() == 1 && root.front() == PATH_SEPARATOR) {
        return !path.empty() && path.front() == PATH_SEPARATOR;
    }
    return path.size() > root.size() && path.compare(0, root.size(), root) == 0 &&
           path[root.size()] == PATH_SEPARATOR;
}
} // namespace

PathIssue CheckPathString(const std::string &path, const PathPolicy &policy)
{
    PathIssue issue = ScanPathComponents(path, policy);
    if (issue != PathIssue::OK) {
        LogReject(issue);
        return issue;
    }
    issue = CheckWithDecodeRounds(path, policy, ScanPathComponents);
    if (issue != PathIssue::OK) {
        LogReject(issue);
    }
    return issue;
}

PathIssue CheckPathComponent(const std::string &name, const PathPolicy &policy)
{
    PathIssue issue = ScanComponent(name, policy);
    if (issue != PathIssue::OK) {
        LogReject(issue);
        return issue;
    }
    issue = CheckWithDecodeRounds(name, policy, ScanComponent);
    if (issue != PathIssue::OK) {
        LogReject(issue);
    }
    return issue;
}

/* 目录创建字符集门（收编自 CheckCopyRule 散落正则，字符集与原正则一致仅去反斜杠）。
 * 注意：\u4E00-\u9FA5 在窄字符正则中按 UTF-8 字节展开为 [0xE4,0xB8,0x80-0xE9,0xBE,0xA5]，
 * 字符类近似"ASCII 白名单 ∪ 0x80-0xE9 字节"——覆盖全部 BMP 中文（lead E4-E9 + 续字节 80-BF），
 * 同时也放行希腊/西里尔等非 CJK 文字（master 原正则即此行为，本 PR 保真继承，未收紧）；
 * 如需真码点语义（0x4E00-0x9FA5 + 扩展 A）属行为变更，应另行评审。
 * 结构合法性（穿越/绝对性等）由 CheckPathString/ResolveCanonical 前置保证。 */
PathIssue CheckCreateDirCharset(const std::string &path)
{
    /* 空串非合法目录创建输入（原正则 * 量词放行空串属宽松语义；生产路径经上游
     * POLICY_PHYSICAL 保证非空，此处收紧不影响可达行为） */
    if (path.empty()) {
        return PathIssue::EMPTY;
    }
    static const std::regex createDirRegex("^[a-zA-Z0-9_\\-/\u4E00-\u9FA5]*$");
    if (!std::regex_match(path, createDirRegex)) {
        LogReject(PathIssue::INVALID_COMPONENT);
        return PathIssue::INVALID_COMPONENT;
    }
    return PathIssue::OK;
}

/* ENOENT 慢路径共用：自深向浅寻找最深已存在祖先（仅容忍 ENOENT，其余 errno 视为不可锚定）。
 * 命中时 ancestorOut 为祖先原始串、resolvedOut 为其 realpath 结果、tailOut 为以分隔符开头的尾段；
 * 全链不存在或遇到非 ENOENT 错误返回 false（调用方 fail-closed）。入参必须已通过绝对性词法校验。 */
bool FindDeepestAncestor(const std::string &path, std::string &ancestorOut, std::string &tailOut,
                         std::string &resolvedOut)
{
    char resolved[PATH_MAX] = { 0 };
    std::string head = path;
    tailOut.clear();
    /* 入参经 CheckPathString(POLICY_PHYSICAL) 保证绝对：rfind('/') 恒命中（npos 分支不可达）；
     * head 收缩至 "/" 时 realpath 恒成功（循环耗尽分支不可达）——两处防御分支移除 */
    while (head.size() > 1) {
        size_t pos = head.rfind(PATH_SEPARATOR);
        tailOut = head.substr(pos) + tailOut;
        head = (pos == 0) ? "/" : head.substr(0, pos);
        if (realpath(head.c_str(), resolved) != nullptr) {
            ancestorOut = head;
            resolvedOut = resolved;
            return true;
        }
        if (errno != ENOENT) {
            return false;
        }
    }
    return false;
}

PathIssue ResolveUnderRoot(std::string &inOutPath, const std::string &root)
{
    if (root.empty() || root.front() != PATH_SEPARATOR) {
        LogReject(PathIssue::NOT_ABSOLUTE);
        return PathIssue::NOT_ABSOLUTE;
    }
    std::string normRoot = root;
    while (normRoot.size() > 1 && normRoot.back() == PATH_SEPARATOR) {
        normRoot.pop_back();
    }
    /* root 中间连续分隔符归一化（与 inOutPath 的处理一致） */
    size_t rootSlash;
    while ((rootSlash = normRoot.find("//")) != std::string::npos) {
        normRoot.erase(rootSlash, 1);
    }
    /* root 为软链或含非规范段时先 canonicalize（root 存在的场合），避免锚定产物的
     * 前缀比对与字面 root 不匹配造成误拒；root 不存在则保持字面值（包含判定
     * 自然 fail-closed，不可能有路径位于不存在的根之下） */
    char rootResolved[PATH_MAX] = { 0 };
    if (realpath(normRoot.c_str(), rootResolved) != nullptr) {
        normRoot = rootResolved;
    }
    PathIssue issue = CheckPathString(inOutPath, POLICY_PHYSICAL);
    if (issue != PathIssue::OK) {
        return issue;
    }

    char resolved[PATH_MAX] = { 0 };
    if (realpath(inOutPath.c_str(), resolved) != nullptr) {
        if (!IsUnderRoot(normRoot, resolved)) {
            LogReject(PathIssue::OUTSIDE_ROOT);
            return PathIssue::OUTSIDE_ROOT;
        }
        inOutPath = resolved;
        return PathIssue::OK;
    }
    if (errno != ENOENT) {
        LogReject(PathIssue::OUTSIDE_ROOT);
        return PathIssue::OUTSIDE_ROOT;
    }
    /* 目标不存在（待创建）：取最深存在祖先锚定，尾段词法校验已在入口完成 */
    std::string ancestor;
    std::string tail;
    std::string resolvedAncestor;
    if (!FindDeepestAncestor(inOutPath, ancestor, tail, resolvedAncestor)) {
        LogReject(PathIssue::OUTSIDE_ROOT);
        return PathIssue::OUTSIDE_ROOT;
    }
    if (!IsUnderRoot(normRoot, resolvedAncestor)) {
        LogReject(PathIssue::OUTSIDE_ROOT);
        return PathIssue::OUTSIDE_ROOT;
    }
    std::string anchor = (resolvedAncestor == "/") ? "" : resolvedAncestor;
    inOutPath = anchor + tail;
    return PathIssue::OK;
}

PathIssue ResolveCanonical(std::string &inOutPath)
{
    /* 尾部分隔符属良性非规范（目录语义等价，realpath 产物不含尾 '/'）：剪除后再比对，
     * 避免带尾 '/' 的目录路径（GetPhysicalPath 保留 URI 尾 '/'，如复制到目录场景）被误拒 */
    while (inOutPath.size() > 1 && inOutPath.back() == PATH_SEPARATOR) {
        inOutPath.pop_back();
    }
    /* 中间连续分隔符属良性非规范（POSIX 语义等价，realpath 会将其归一为单 '/'）：
     * 预归一化后再比对，确保与 realpath 的处理结果一致，不做过渡拦截 */
    size_t slashPos;
    while ((slashPos = inOutPath.find("//")) != std::string::npos) {
        inOutPath.erase(slashPos, 1);
    }
    PathIssue issue = CheckPathString(inOutPath, POLICY_PHYSICAL);
    if (issue != PathIssue::OK) {
        return issue;
    }
    char resolved[PATH_MAX] = { 0 };
    if (realpath(inOutPath.c_str(), resolved) != nullptr) {
        if (inOutPath != resolved) {
            /* 存在软链或非规范形态（./ 段等），语义对齐 CheckValidPath：拒绝 */
            LogReject(PathIssue::NOT_CANONICAL);
            return PathIssue::NOT_CANONICAL;
        }
        return PathIssue::OK;
    }
    if (errno != ENOENT) {
        LogReject(PathIssue::OUTSIDE_ROOT);
        return PathIssue::OUTSIDE_ROOT;
    }
    /* 目标不存在：最深存在祖先必须与 realpath 结果一致，尾段词法校验已在入口完成 */
    std::string ancestor;
    std::string tail;
    std::string resolvedAncestor;
    if (!FindDeepestAncestor(inOutPath, ancestor, tail, resolvedAncestor)) {
        LogReject(PathIssue::OUTSIDE_ROOT);
        return PathIssue::OUTSIDE_ROOT;
    }
    if (ancestor != resolvedAncestor) {
        LogReject(PathIssue::NOT_CANONICAL);
        return PathIssue::NOT_CANONICAL;
    }
    std::string anchor = (resolvedAncestor == "/") ? "" : resolvedAncestor;
    inOutPath = anchor + tail;
    return PathIssue::OK;
}

const char *IssueName(PathIssue issue)
{
    switch (issue) {
        case PathIssue::OK:
            return "OK";
        case PathIssue::EMPTY:
            return "EMPTY";
        case PathIssue::TOO_LONG:
            return "TOO_LONG";
        case PathIssue::NUL_EMBEDDED:
            return "NUL_EMBEDDED";
        case PathIssue::CTRL_CHAR:
            return "CTRL_CHAR";
        case PathIssue::TRAVERSAL:
            return "TRAVERSAL";
        case PathIssue::ENCODED_TRAVERSAL:
            return "ENCODED_TRAVERSAL";
        case PathIssue::PERSISTENT_ENCODING:
            return "PERSISTENT_ENCODING";
        case PathIssue::INVALID_UTF8:
            return "INVALID_UTF8";
        case PathIssue::NOT_ABSOLUTE:
            return "NOT_ABSOLUTE";
        case PathIssue::BACKSLASH:
            return "BACKSLASH";
        case PathIssue::OUTSIDE_ROOT:
            return "OUTSIDE_ROOT";
        case PathIssue::ABSOLUTE_ENTRY:
            return "ABSOLUTE_ENTRY";
        case PathIssue::INVALID_COMPONENT:
            return "INVALID_COMPONENT";
        case PathIssue::NOT_CANONICAL:
            return "NOT_CANONICAL";
        default:
            return "UNKNOWN";
    }
}
} // namespace PathGuard
} // namespace DistributedFile
} // namespace Storage
} // namespace OHOS
