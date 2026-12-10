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

#ifndef DISTRIBUTED_FILE_PATH_GUARD_H
#define DISTRIBUTED_FILE_PATH_GUARD_H

#include <climits>
#include <cstdint>
#include <string>
#include <string_view>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#ifndef NAME_MAX
#define NAME_MAX 255
#endif

namespace OHOS {
namespace Storage {
namespace DistributedFile {
namespace PathGuard {
/*
 * 统一路径穿越校验工具族（安全红线）。
 *
 * 三层入口：
 *   L1 CheckPathString     —— 纯字符串级：字面穿越（../ ..\）、URL 编码迭代穿越、
 *                             反斜杠、控制字符、内嵌 NUL、长度、绝对性；
 *   L2 CheckPathComponent  —— 单组件级（bundleName/instanceId/文件名）：禁止分隔符与 ".."；
 *   L3 ResolveUnderRoot    —— 文件系统锚定：realpath 解析结果必须位于指定根内，
 *                             后续必须使用解析后的路径；不存在的路径按最深存在祖先锚定；
 *     ResolveCanonical     —— 文件系统锚定（无指定根）：存在路径必须与 realpath 结果
 *                             完全一致（任何软链/非规范形态拒绝），语义对齐 SandboxHelper::CheckValidPath。
 *
 * 策略与例外表：所有预设均为 constexpr，新增预设必须经安全评审。
 * 拒绝一律 fail-closed 并打 ERROR 级安全日志（原因码 %{public}，不打印路径明文）。
 * 长度口径：路径按 PATH_MAX（含结尾 NUL）用 >=；单组件按 NAME_MAX（255 合法）用 >。
 */
enum class PathIssue : int32_t {
    OK = 0,
    EMPTY = 1,
    TOO_LONG = 2,
    NUL_EMBEDDED = 3,
    CTRL_CHAR = 4,
    TRAVERSAL = 5,
    ENCODED_TRAVERSAL = 6,
    PERSISTENT_ENCODING = 7,
    INVALID_UTF8 = 8,
    NOT_ABSOLUTE = 9,
    BACKSLASH = 10,
    OUTSIDE_ROOT = 11,
    ABSOLUTE_ENTRY = 12,
    INVALID_COMPONENT = 13,
    NOT_CANONICAL = 14,     /* 存在路径与 realpath 结果不一致（含软链、./ 段等非规范形态） */
};

struct PathPolicy {
    bool requireAbsolute = true;
    bool uriDecodeAware = true;
    bool requireUtf8 = false;
    bool allowBackslash = false;
    bool forbidLeadingSeparator = false;
    uint32_t maxLen = PATH_MAX;
};

/* instanceId 组件长度上限（daemon 既有界，与 sessionId 同为 IPC 直控组件） */
inline constexpr uint32_t INSTANCE_ID_MAX_LEN = 256;

/* 例外表：预设常量，新增需安全评审 */
inline constexpr PathPolicy POLICY_PHYSICAL {};
inline constexpr PathPolicy POLICY_URI { .requireAbsolute = false, .requireUtf8 = true };
inline constexpr PathPolicy POLICY_ZIP_ENTRY { .requireAbsolute = false, .forbidLeadingSeparator = true };
inline constexpr PathPolicy POLICY_COMPONENT { .maxLen = NAME_MAX };
inline constexpr PathPolicy POLICY_INSTANCE_ID { .maxLen = INSTANCE_ID_MAX_LEN };
inline constexpr PathPolicy POLICY_BACKSLASH_TOLERANT { .allowBackslash = true };

/* L1：纯字符串校验（对完整入参字符串，含 '?' 及其后缀），任何 IPC/SoftBus/解压入口的外部路径先走这里 */
PathIssue CheckPathString(const std::string &path, const PathPolicy &policy = POLICY_PHYSICAL);

/* L2：单组件校验（bundleName、instanceId、文件名等），拒绝分隔符与 ".." */
PathIssue CheckPathComponent(const std::string &name, const PathPolicy &policy = POLICY_COMPONENT);

/* 目录创建字符集白名单（收编自 CheckCopyRule 散落正则，已去除反斜杠）：
 * [A-Za-z0-9_\-/] 与 CJK；结构合法性（穿越/绝对性等）由 CheckPathString/ResolveCanonical 前置保证 */
PathIssue CheckCreateDirCharset(const std::string &path);

/* L3：realpath 锚定到指定根，inOutPath 回写为解析后的路径，后续必须使用该结果 */
PathIssue ResolveUnderRoot(std::string &inOutPath, const std::string &root);

/* L3：无根锚定，存在路径必须与 realpath 结果一致；不存在路径按最深存在祖先锚定 */
PathIssue ResolveCanonical(std::string &inOutPath);

/* 日志/排障用的原因码名称 */
const char *IssueName(PathIssue issue);
} // namespace PathGuard
} // namespace DistributedFile
} // namespace Storage
} // namespace OHOS

#endif // DISTRIBUTED_FILE_PATH_GUARD_H
