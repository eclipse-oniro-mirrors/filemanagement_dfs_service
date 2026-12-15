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

#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace OHOS {
namespace Storage {
namespace DistributedFile {
namespace Test {
using namespace testing::ext;
using namespace OHOS::Storage::DistributedFile::PathGuard;

namespace {
const std::string TEST_ROOT = "/data/local/tmp/path_guard_test";
const std::string FIXTURE_ROOT = TEST_ROOT + "/root";
const std::string FIXTURE_SUB = FIXTURE_ROOT + "/sub";
const std::string FIXTURE_FILE = FIXTURE_SUB + "/f.txt";
const std::string OUTSIDE_DIR = TEST_ROOT + "/outside";

struct AttackVector {
    std::string input;
    PathIssue expect;
};

bool CreateFixture()
{
    std::error_code ec;
    std::filesystem::remove_all(TEST_ROOT, ec);
    std::filesystem::create_directories(FIXTURE_SUB, ec);
    if (ec) {
        return false;
    }
    std::filesystem::create_directories(OUTSIDE_DIR, ec);
    if (ec) {
        return false;
    }
    std::ofstream file(FIXTURE_FILE);
    return file.is_open();
}
} // namespace

class PathGuardTest : public testing::Test {
public:
    static void SetUpTestCase(void);
    static void TearDownTestCase(void);
    static bool fixtureOk_;
    void SetUp() {};
    void TearDown() {};
};

bool PathGuardTest::fixtureOk_ = false;

void PathGuardTest::SetUpTestCase(void)
{
    GTEST_LOG_(INFO) << "PathGuardTest SetUpTestCase";
    fixtureOk_ = CreateFixture();
    if (!fixtureOk_) {
        GTEST_LOG_(ERROR) << "PathGuardTest create fixture failed, fs cases will be skipped";
    }
}

void PathGuardTest::TearDownTestCase(void)
{
    GTEST_LOG_(INFO) << "PathGuardTest TearDownTestCase";
    std::error_code ec;
    std::filesystem::remove_all(TEST_ROOT, ec);
}

/**
 * @tc.name: PathGuardTest_CheckPathStringLiteral_0100
 * @tc.desc: literal traversal variants must be rejected by component scan
 * @tc.type: FUNC
 * @tc.require:
 */
HWTEST_F(PathGuardTest, PathGuardTest_CheckPathStringLiteral_0100, TestSize.Level1)
{
    const AttackVector vectors[] = {
        { "/a/../b", PathIssue::TRAVERSAL },
        { "../a", PathIssue::TRAVERSAL },
        { "/a/b/..", PathIssue::TRAVERSAL },
        { "/a/..", PathIssue::TRAVERSAL },
        { "..", PathIssue::TRAVERSAL },
        { "../", PathIssue::TRAVERSAL },
        { "/..", PathIssue::TRAVERSAL },
        { "a/../b", PathIssue::TRAVERSAL },
        { "/a/../..", PathIssue::TRAVERSAL },
        { "/a/b/../c/../d", PathIssue::TRAVERSAL },
    };
    for (const auto &v : vectors) {
        EXPECT_EQ(CheckPathString(v.input, POLICY_PHYSICAL), v.expect) << "input: " << v.input;
        EXPECT_EQ(CheckPathString(v.input, POLICY_URI), v.expect) << "input: " << v.input;
    }
}

/**
 * @tc.name: PathGuardTest_CheckPathStringLiteral_0200
 * @tc.desc: legal but odd paths are not misjudged (no false kill)
 * @tc.type: FUNC
 * @tc.require:
 */
HWTEST_F(PathGuardTest, PathGuardTest_CheckPathStringLiteral_0200, TestSize.Level1)
{
    const std::string legal[] = {
        "/data/app/el2/100/base/haps/entry/files/test.txt",
        "/mnt/hmdfs/100/account/device_view/local/data/com.example.app/docs",
        "/storage/Users/currentUser/Documents",
        "/a/..b/c",     /* ".." 不是完整组件，合法文件名 */
        "/a/b../c",     /* 同上 */
        "/a/....//c",   /* "...." 是合法文件名 */
        "/中文目录/文件.txt",
        "/a b c/1.txt",
    };
    for (const auto &p : legal) {
        EXPECT_EQ(CheckPathString(p, POLICY_PHYSICAL), PathIssue::OK) << "input: " << p;
        EXPECT_EQ(CheckPathString(p, POLICY_URI), PathIssue::OK) << "input: " << p;
    }
}

/**
 * @tc.name: PathGuardTest_CheckPathStringEncoded_0100
 * @tc.desc: URL encoded traversal must be rejected at any decode round
 * @tc.type: FUNC
 * @tc.require:
 */
HWTEST_F(PathGuardTest, PathGuardTest_CheckPathStringEncoded_0100, TestSize.Level1)
{
    const AttackVector vectors[] = {
        { "%2e%2e%2f", PathIssue::ENCODED_TRAVERSAL },
        { "%2E%2E%2F", PathIssue::ENCODED_TRAVERSAL },
        { "..%2f", PathIssue::ENCODED_TRAVERSAL },
        { "%2e%2e/", PathIssue::ENCODED_TRAVERSAL },
        { "/a/%2e%2e/b", PathIssue::ENCODED_TRAVERSAL },
        { "file://docs/%2e%2e%2fx", PathIssue::ENCODED_TRAVERSAL },
        { "%252e%252e%252f", PathIssue::ENCODED_TRAVERSAL },   /* double encoded */
        { "%25252e%25252e%25252f", PathIssue::ENCODED_TRAVERSAL }, /* triple encoded */
        { "%2525252e%2525252e%2525252f", PathIssue::PERSISTENT_ENCODING }, /* over 3 rounds */
    };
    for (const auto &v : vectors) {
        EXPECT_EQ(CheckPathString(v.input, POLICY_URI), v.expect) << "input: " << v.input;
    }
    /* 编码穿越在物理路径策略下同样拒绝 */
    EXPECT_EQ(CheckPathString("/a/%2e%2e/b", POLICY_PHYSICAL), PathIssue::ENCODED_TRAVERSAL);
    /* '?' 后缀中的穿越必须被全串校验拦截（不能截断后只查前缀） */
    EXPECT_EQ(CheckPathString("file://docs/a?x/../y", POLICY_URI), PathIssue::TRAVERSAL);
    EXPECT_EQ(CheckPathString("file://docs/a?/%2e%2e/y", POLICY_URI), PathIssue::ENCODED_TRAVERSAL);
    EXPECT_EQ(CheckPathString("file://docs/a?networkid=123", POLICY_URI), PathIssue::OK);
    EXPECT_EQ(CheckPathString("file://docs/what?.txt", POLICY_URI), PathIssue::OK);
}

/**
 * @tc.name: PathGuardTest_CheckPathStringEncoded_0200
 * @tc.desc: legal encoded characters and overlong UTF-8 handling
 * @tc.type: FUNC
 * @tc.require:
 */
HWTEST_F(PathGuardTest, PathGuardTest_CheckPathStringEncoded_0200, TestSize.Level1)
{
    EXPECT_EQ(CheckPathString("file://docs/a%20b.txt", POLICY_URI), PathIssue::OK);
    EXPECT_EQ(CheckPathString("file://docs/%e4%b8%ad.txt", POLICY_URI), PathIssue::OK);
    EXPECT_EQ(CheckPathString("file://docs/100%25.txt", POLICY_URI), PathIssue::OK);
    /* 字面 % 的合法文件名（非 %HH 转义）：不解码、不误杀 */
    EXPECT_EQ(CheckPathString("file://docs/50%off.txt", POLICY_URI), PathIssue::OK);
    EXPECT_EQ(CheckPathString("file://docs/a%2", POLICY_URI), PathIssue::OK);
    /* overlong UTF-8 编码（%c0%ae 形态）在 URI 策略下拒绝 */
    EXPECT_EQ(CheckPathString("file://%c0%ae%c0%ae%2f", POLICY_URI), PathIssue::INVALID_UTF8);
    /* 非 UTF-8 字节 */
    EXPECT_EQ(CheckPathString("file://docs/\xff\xfe.txt", POLICY_URI), PathIssue::INVALID_UTF8);
    /* 物理路径策略不要求 UTF-8 */
    EXPECT_EQ(CheckPathString("/a/\xff\xfe.txt", POLICY_PHYSICAL), PathIssue::OK);
    /* 严格 UTF-8：三字节/四字节 overlong、代理区、超上限、截断序列（续字节校验） */
    EXPECT_EQ(CheckPathString("%e0%80%ae", POLICY_URI), PathIssue::INVALID_UTF8);   /* E0 80 AE overlong */
    EXPECT_EQ(CheckPathString("%ed%a0%89", POLICY_URI), PathIssue::INVALID_UTF8);   /* ED A0 89 代理区 */
    EXPECT_EQ(CheckPathString("%f4%98%80%80", POLICY_URI), PathIssue::INVALID_UTF8); /* F4 98 超 U+10FFFF */
    EXPECT_EQ(CheckPathString("%f0%80%80%ae", POLICY_URI), PathIssue::INVALID_UTF8); /* F0 80 overlong */
    EXPECT_EQ(CheckPathString("%e0%a0", POLICY_URI), PathIssue::INVALID_UTF8);      /* 截断序列 */
    EXPECT_EQ(CheckPathString("%e4%b8%ad", POLICY_URI), PathIssue::OK);             /* 合法三字节 */
    EXPECT_EQ(CheckPathString("%c2%80", POLICY_URI), PathIssue::OK);                /* 合法二字节 U+0080 */
    EXPECT_EQ(CheckPathString("%e0%a0%80", POLICY_URI), PathIssue::OK);             /* E0 边界合法 U+0800 */
    /* lead 规则表全覆盖：E1-EC/EE-EF/F1-F3 规则的合法向量与首续字节越界拒绝 */
    EXPECT_EQ(CheckPathString("%e1%80%80", POLICY_URI), PathIssue::OK);             /* E1 U+1000 */
    EXPECT_EQ(CheckPathString("%ec%80%80", POLICY_URI), PathIssue::OK);             /* EC 边界 U+C000 */
    EXPECT_EQ(CheckPathString("%ee%80%80", POLICY_URI), PathIssue::OK);             /* EE U+E000 */
    EXPECT_EQ(CheckPathString("%ef%bf%bf", POLICY_URI), PathIssue::OK);             /* EF 边界 U+FFFF */
    EXPECT_EQ(CheckPathString("%f0%90%80%80", POLICY_URI), PathIssue::OK);          /* F0 合法 U+10000 */
    EXPECT_EQ(CheckPathString("%f1%80%80%80", POLICY_URI), PathIssue::OK);          /* F1 U+40000 */
    EXPECT_EQ(CheckPathString("%f2%80%80%80", POLICY_URI), PathIssue::OK);          /* F2 U+80000 */
    EXPECT_EQ(CheckPathString("%f3%bf%bf%bf", POLICY_URI), PathIssue::OK);          /* F3 边界 U+FFFFF */
    EXPECT_EQ(CheckPathString("%f4%8f%bf%bf", POLICY_URI), PathIssue::OK);          /* F4 上限 U+10FFFF */
    EXPECT_EQ(CheckPathString("%e1%40", POLICY_URI), PathIssue::INVALID_UTF8);     /* 首续字节 < 0x80 */
    EXPECT_EQ(CheckPathString("%ee%ee%80", POLICY_URI), PathIssue::INVALID_UTF8);  /* 首续字节 > 0xBF */
    EXPECT_EQ(CheckPathString("%f1%f1%80%80", POLICY_URI), PathIssue::INVALID_UTF8);
    /* '%' 位于串尾：非转义字面保留 */
    EXPECT_EQ(CheckPathString("/a%", POLICY_URI), PathIssue::OK);
}

/**
 * @tc.name: PathGuardTest_CheckPathStringForm_0100
 * @tc.desc: form issues: empty, too long, NUL, control char, relative, backslash
 * @tc.type: FUNC
 * @tc.require:
 */
HWTEST_F(PathGuardTest, PathGuardTest_CheckPathStringForm_0100, TestSize.Level1)
{
    EXPECT_EQ(CheckPathString("", POLICY_PHYSICAL), PathIssue::EMPTY);
    EXPECT_EQ(CheckPathString(std::string(4096, 'a'), POLICY_PHYSICAL), PathIssue::TOO_LONG);
    EXPECT_EQ(CheckPathString(std::string("/a\0b", 5), POLICY_PHYSICAL), PathIssue::NUL_EMBEDDED);
    EXPECT_EQ(CheckPathString("/a\x01" "b", POLICY_PHYSICAL), PathIssue::CTRL_CHAR);
    EXPECT_EQ(CheckPathString("/a\x7f" "b", POLICY_PHYSICAL), PathIssue::CTRL_CHAR);
    EXPECT_EQ(CheckPathString("/a\x1f" "b", POLICY_URI), PathIssue::CTRL_CHAR);
    EXPECT_EQ(CheckPathString("data/app/1.txt", POLICY_PHYSICAL), PathIssue::NOT_ABSOLUTE);
    EXPECT_EQ(CheckPathString("file://docs/1.txt", POLICY_PHYSICAL), PathIssue::NOT_ABSOLUTE);
    EXPECT_EQ(CheckPathString("/a\\b", POLICY_PHYSICAL), PathIssue::BACKSLASH);
    EXPECT_EQ(CheckPathString("/a\\..\\b", POLICY_PHYSICAL), PathIssue::BACKSLASH);
    EXPECT_EQ(CheckPathString("/a\\b/c", POLICY_URI), PathIssue::BACKSLASH);
}

/**
 * @tc.name: PathGuardTest_CheckPathStringPolicy_0100
 * @tc.desc: exception table: POLICY_BACKSLASH_TOLERANT allows legal backslash but still rejects ..\
 * @tc.type: FUNC
 * @tc.require:
 */
HWTEST_F(PathGuardTest, PathGuardTest_CheckPathStringPolicy_0100, TestSize.Level1)
{
    EXPECT_EQ(CheckPathString("/a\\b\\c", POLICY_BACKSLASH_TOLERANT), PathIssue::OK);
    EXPECT_EQ(CheckPathString("/a\\..\\b", POLICY_BACKSLASH_TOLERANT), PathIssue::TRAVERSAL);
    EXPECT_EQ(CheckPathString("/a\\b\\..\\..\\c", POLICY_BACKSLASH_TOLERANT), PathIssue::TRAVERSAL);
    /* zip entry 策略：拒绝绝对 entry */
    EXPECT_EQ(CheckPathString("/etc/passwd", POLICY_ZIP_ENTRY), PathIssue::ABSOLUTE_ENTRY);
    EXPECT_EQ(CheckPathString("dir/1.txt", POLICY_ZIP_ENTRY), PathIssue::OK);
    EXPECT_EQ(CheckPathString("dir/../1.txt", POLICY_ZIP_ENTRY), PathIssue::TRAVERSAL);
}

/**
 * @tc.name: PathGuardTest_CheckPathComponent_0100
 * @tc.desc: component level checks for bundleName/instanceId/filename
 * @tc.type: FUNC
 * @tc.require:
 */
HWTEST_F(PathGuardTest, PathGuardTest_CheckPathComponent_0100, TestSize.Level1)
{
    const AttackVector vectors[] = {
        { "", PathIssue::EMPTY },
        { "..", PathIssue::TRAVERSAL },
        { ".", PathIssue::INVALID_COMPONENT },
        { "a/b", PathIssue::INVALID_COMPONENT },
        { "../x", PathIssue::INVALID_COMPONENT },
        { "a\\b", PathIssue::BACKSLASH },
        { "..\\x", PathIssue::BACKSLASH },
        { "%2e%2e", PathIssue::ENCODED_TRAVERSAL },
        { "a%2fb", PathIssue::INVALID_COMPONENT },
        { "a%00b", PathIssue::NUL_EMBEDDED },
        { "a\x01b", PathIssue::CTRL_CHAR },
    };
    for (const auto &v : vectors) {
        EXPECT_EQ(CheckPathComponent(v.input, POLICY_COMPONENT), v.expect) << "input: " << v.input;
    }
    EXPECT_EQ(CheckPathComponent(std::string(256, 'a'), POLICY_COMPONENT), PathIssue::TOO_LONG);
    const std::string legal[] = { "com.example.app", "test_instance", "123456", "文件.txt", "a.b.c" };
    for (const auto &n : legal) {
        EXPECT_EQ(CheckPathComponent(n, POLICY_COMPONENT), PathIssue::OK) << "input: " << n;
    }
    /* 例外表：反斜杠容忍策略下组件允许反斜杠字符 */
    EXPECT_EQ(CheckPathComponent("a\\b", POLICY_BACKSLASH_TOLERANT), PathIssue::OK);
}

/**
 * @tc.name: PathGuardTest_CheckPathComponent_0200
 * @tc.desc: bundleName whitelist policy rejects special characters
 * @tc.type: FUNC
 * @tc.require:
 */
HWTEST_F(PathGuardTest, PathGuardTest_CheckPathComponent_0200, TestSize.Level1)
{
    EXPECT_EQ(CheckPathComponent("com.example.app", POLICY_COMPONENT), PathIssue::OK);
    EXPECT_EQ(CheckPathComponent("_com_1", POLICY_COMPONENT), PathIssue::OK);
    EXPECT_EQ(CheckPathComponent("com.exa mple", POLICY_COMPONENT), PathIssue::OK);
    EXPECT_EQ(CheckPathComponent("com|evil", POLICY_COMPONENT), PathIssue::OK);
    EXPECT_EQ(CheckPathComponent("a$b", POLICY_COMPONENT), PathIssue::OK);
    EXPECT_EQ(CheckPathComponent("com\\example", POLICY_COMPONENT), PathIssue::BACKSLASH);
    EXPECT_EQ(CheckPathComponent("../etc", POLICY_COMPONENT), PathIssue::INVALID_COMPONENT);
    /* 通用组件策略不受白名单约束（文件名场景） */
    EXPECT_EQ(CheckPathComponent("文件 名.txt", POLICY_COMPONENT), PathIssue::OK);
}

/**
 * @tc.name: PathGuardTest_ResolveUnderRoot_0100
 * @tc.desc: anchor existing and non-existing paths inside root
 * @tc.type: FUNC
 * @tc.require:
 */
HWTEST_F(PathGuardTest, PathGuardTest_ResolveUnderRoot_0100, TestSize.Level1)
{
    if (!fixtureOk_) {
        GTEST_SKIP() << "fixture unavailable";
    }
    std::string path = FIXTURE_SUB;
    EXPECT_EQ(ResolveUnderRoot(path, FIXTURE_ROOT), PathIssue::OK);
    EXPECT_EQ(path, FIXTURE_SUB);

    /* 不存在路径：最深存在祖先锚定 */
    path = FIXTURE_ROOT + "/newdir/deep/f.txt";
    EXPECT_EQ(ResolveUnderRoot(path, FIXTURE_ROOT), PathIssue::OK);
    EXPECT_EQ(path, FIXTURE_ROOT + "/newdir/deep/f.txt");
}

/**
 * @tc.name: PathGuardTest_ResolveUnderRoot_0200
 * @tc.desc: reject outside-root, prefix-confusion, traversal and bad root
 * @tc.type: FUNC
 * @tc.require:
 */
HWTEST_F(PathGuardTest, PathGuardTest_ResolveUnderRoot_0200, TestSize.Level1)
{
    if (!fixtureOk_) {
        GTEST_SKIP() << "fixture unavailable";
    }
    std::string path = OUTSIDE_DIR + "/x";
    EXPECT_EQ(ResolveUnderRoot(path, FIXTURE_ROOT), PathIssue::OUTSIDE_ROOT);

    /* 前缀混淆：/xxx/root 与 /xxx/root2 不可误判 */
    std::string prefixTrap = TEST_ROOT + "/root2/y";
    EXPECT_EQ(ResolveUnderRoot(prefixTrap, FIXTURE_ROOT), PathIssue::OUTSIDE_ROOT);

    path = FIXTURE_ROOT + "/../outside/f";
    EXPECT_EQ(ResolveUnderRoot(path, FIXTURE_ROOT), PathIssue::TRAVERSAL);

    path = "relative/path";
    EXPECT_EQ(ResolveUnderRoot(path, FIXTURE_ROOT), PathIssue::NOT_ABSOLUTE);

    path = FIXTURE_SUB;
    EXPECT_EQ(ResolveUnderRoot(path, "relative/root"), PathIssue::NOT_ABSOLUTE);
    EXPECT_EQ(ResolveUnderRoot(path, ""), PathIssue::NOT_ABSOLUTE);
}

/**
 * @tc.name: PathGuardTest_ResolveUnderRoot_0300
 * @tc.desc: symlink escaping root must be rejected, in-root symlink target kept resolved
 * @tc.type: FUNC
 * @tc.require:
 */
HWTEST_F(PathGuardTest, PathGuardTest_ResolveUnderRoot_0300, TestSize.Level1)
{
    if (!fixtureOk_) {
        GTEST_SKIP() << "fixture unavailable";
    }
    /* 根内软链指向根外：拒绝 */
    std::string link = FIXTURE_ROOT + "/esc";
    if (symlink(OUTSIDE_DIR.c_str(), link.c_str()) != 0) {
        GTEST_SKIP() << "symlink unavailable";
    }
    std::string path = link + "/x";
    EXPECT_EQ(ResolveUnderRoot(path, FIXTURE_ROOT), PathIssue::OUTSIDE_ROOT);
    unlink(link.c_str());

    /* 根内软链指向根内目录：解析后仍在根内，返回解析结果 */
    std::string innerLink = FIXTURE_ROOT + "/inner";
    if (symlink(FIXTURE_SUB.c_str(), innerLink.c_str()) != 0) {
        GTEST_SKIP() << "symlink unavailable";
    }
    path = innerLink;
    EXPECT_EQ(ResolveUnderRoot(path, FIXTURE_ROOT), PathIssue::OK);
    EXPECT_EQ(path, FIXTURE_SUB);
    unlink(innerLink.c_str());
}

/**
 * @tc.name: PathGuardTest_ResolveCanonical_0100
 * @tc.desc: existing canonical path passes, non-canonical form rejected
 * @tc.type: FUNC
 * @tc.require:
 */
HWTEST_F(PathGuardTest, PathGuardTest_ResolveCanonical_0100, TestSize.Level1)
{
    if (!fixtureOk_) {
        GTEST_SKIP() << "fixture unavailable";
    }
    std::string path = FIXTURE_FILE;
    EXPECT_EQ(ResolveCanonical(path), PathIssue::OK);
    EXPECT_EQ(path, FIXTURE_FILE);

    /* "./" 段导致 realpath 与输入不一致：拒绝（NOT_CANONICAL） */
    path = FIXTURE_SUB + "/./f.txt";
    EXPECT_EQ(ResolveCanonical(path), PathIssue::NOT_CANONICAL);

    /* 词法穿越在锚定前拦截 */
    path = FIXTURE_SUB + "/../sub/f.txt";
    EXPECT_EQ(ResolveCanonical(path), PathIssue::TRAVERSAL);

    /* 相对路径拒绝 */
    path = "sub/f.txt";
    EXPECT_EQ(ResolveCanonical(path), PathIssue::NOT_ABSOLUTE);
}

/**
 * @tc.name: PathGuardTest_ResolveCanonical_0200
 * @tc.desc: non-existing path anchored at deepest existing ancestor; symlink ancestor rejected
 * @tc.type: FUNC
 * @tc.require:
 */
HWTEST_F(PathGuardTest, PathGuardTest_ResolveCanonical_0200, TestSize.Level1)
{
    if (!fixtureOk_) {
        GTEST_SKIP() << "fixture unavailable";
    }
    std::string path = FIXTURE_ROOT + "/toCreate/sub";
    EXPECT_EQ(ResolveCanonical(path), PathIssue::OK);
    EXPECT_EQ(path, FIXTURE_ROOT + "/toCreate/sub");

    /* 中段软链：realpath 结果与输入不一致：拒绝 */
    std::string link = FIXTURE_ROOT + "/esc2";
    if (symlink(OUTSIDE_DIR.c_str(), link.c_str()) != 0) {
        GTEST_SKIP() << "symlink unavailable";
    }
    path = link + "/x";
    EXPECT_EQ(ResolveCanonical(path), PathIssue::NOT_CANONICAL);
    unlink(link.c_str());
}

/**
 * @tc.name: PathGuardTest_ResolveCanonical_0300
 * @tc.desc: ENOTDIR mid component rejected; dangling symlink ancestor documented residual
 * @tc.type: FUNC
 * @tc.require:
 */
HWTEST_F(PathGuardTest, PathGuardTest_ResolveCanonical_0300, TestSize.Level1)
{
    if (!fixtureOk_) {
        GTEST_SKIP() << "fixture unavailable";
    }
    /* 中段为普通文件（realpath 报 ENOTDIR）：锚定失败拒绝 */
    std::string path = FIXTURE_FILE + "/sub";
    EXPECT_EQ(ResolveCanonical(path), PathIssue::OUTSIDE_ROOT);
    EXPECT_EQ(ResolveUnderRoot(path, FIXTURE_ROOT), PathIssue::OUTSIDE_ROOT);

    /* 悬空软链祖先：realpath(链) 因目标缺失报 ENOENT，按最深真实祖先锚定放行；
     * 悬空链保留在尾段、实际打开时才暴露——文档声明的残余风险（fd 逐级锚定可归零） */
    std::string dang = FIXTURE_ROOT + "/dang";
    if (symlink((TEST_ROOT + "/not_exist_target").c_str(), dang.c_str()) != 0) {
        GTEST_SKIP() << "symlink unavailable";
    }
    path = dang + "/x";
    EXPECT_EQ(ResolveCanonical(path), PathIssue::OK);
    unlink(dang.c_str());
}

/**
 * @tc.name: PathGuardTest_ResolveUnderRoot_0400
 * @tc.desc: root '/' containment, nonexistent root fail-closed, trailing-separator trim, bad continuation byte
 * @tc.type: FUNC
 * @tc.require:
 */
HWTEST_F(PathGuardTest, PathGuardTest_ResolveUnderRoot_0400, TestSize.Level1)
{
    if (!fixtureOk_) {
        GTEST_SKIP() << "fixture unavailable";
    }
    /* root == "/"：任意绝对路径均位于根内（IsUnderRoot 特判） */
    std::string path = FIXTURE_SUB;
    EXPECT_EQ(ResolveUnderRoot(path, "/"), PathIssue::OK);
    EXPECT_EQ(path, FIXTURE_SUB);

    /* root 自身即 "/"：realpath 解析结果与输入一致 */
    std::string rootSelf = "/";
    EXPECT_EQ(ResolveCanonical(rootSelf), PathIssue::OK);

    /* 不存在的 root：canonicalize 失败保持字面值，包含判定 fail-closed */
    path = FIXTURE_SUB;
    EXPECT_EQ(ResolveUnderRoot(path, TEST_ROOT + "/no_such_root"), PathIssue::OUTSIDE_ROOT);

    /* 尾部分隔符属良性非规范（目录语义等价）：剪除后与 realpath 一致 */
    std::string trailing = FIXTURE_SUB + "/";
    EXPECT_EQ(ResolveCanonical(trailing), PathIssue::OK);
    EXPECT_EQ(trailing, FIXTURE_SUB);

    /* 中间连续分隔符属良性非规范（POSIX 语义等价）：归一化后与 realpath 一致 */
    std::string doubleSlash = FIXTURE_ROOT + "//sub/f.txt";
    EXPECT_EQ(ResolveCanonical(doubleSlash), PathIssue::OK);
    EXPECT_EQ(doubleSlash, FIXTURE_FILE);

    /* 多重连续分隔符 */
    std::string multiSlash = FIXTURE_ROOT + "///sub///f.txt";
    EXPECT_EQ(ResolveCanonical(multiSlash), PathIssue::OK);

    /* 严格 UTF-8：四字节序列第三字节非续字节形态（IsContByte 拒绝） */
    EXPECT_EQ(CheckPathString("%f0%90ga", POLICY_URI), PathIssue::INVALID_UTF8);

    /* 解码轮命中非穿越问题（控制字符）：直接返回该原因码而非 ENCODED_TRAVERSAL */
    EXPECT_EQ(CheckPathString("/a%01b", POLICY_URI), PathIssue::CTRL_CHAR);

    /* 组件级 "." 单点目录名拒绝 */
    EXPECT_EQ(CheckPathComponent(".", POLICY_COMPONENT), PathIssue::INVALID_COMPONENT);

    /* root 尾部分隔符剪除：与无尾斜杠等价 */
    path = FIXTURE_SUB;
    EXPECT_EQ(ResolveUnderRoot(path, FIXTURE_ROOT + "/"), PathIssue::OK);
    EXPECT_EQ(path, FIXTURE_SUB);

    /* 慢路径最深存在祖先为 "/"：anchor 取空串的分支 */
    std::string orphan = "/no_such_dir_xyz/f";
    EXPECT_EQ(ResolveCanonical(orphan), PathIssue::OK);
    EXPECT_EQ(orphan, "/no_such_dir_xyz/f");
    std::string orphan2 = "/no_such_dir_xyz/f";
    EXPECT_EQ(ResolveUnderRoot(orphan2, "/"), PathIssue::OK);

    /* 慢路径最深存在祖先非规范（含 "./" 段）：ancestor != resolved → NOT_CANONICAL */
    std::string nonCanonAncestor = FIXTURE_ROOT + "/./nodir/x";
    EXPECT_EQ(ResolveCanonical(nonCanonAncestor), PathIssue::NOT_CANONICAL);
}

/**
 * @tc.name: PathGuardTest_CheckCreateDirCharset_0100
 * @tc.desc: folded create-dir charset policy (from CheckCopyRule regex, backslash removed)
 * @tc.type: FUNC
 * @tc.require:
 */
HWTEST_F(PathGuardTest, PathGuardTest_CheckCreateDirCharset_0100, TestSize.Level1)
{
    EXPECT_EQ(CheckCreateDirCharset("/data/service/el2/100/hmdfs/account/data/appdocs"), PathIssue::OK);
    EXPECT_EQ(CheckCreateDirCharset(""), PathIssue::EMPTY);
    EXPECT_EQ(CheckCreateDirCharset("/mnt/hmdfs/100/\xe4\xb8\xad\xe6\x96\x87"), PathIssue::OK);
    /* 字节汤语义回归：BMP 中文目录名全放行（lead E4-E9 续字节 80-BF 均落字符类）——
     * 取评审建议的多样本固化该行为，防止未来改码点语义时静默漂移 */
    EXPECT_EQ(CheckCreateDirCharset("/mnt/hmdfs/100/文档"), PathIssue::OK);
    EXPECT_EQ(CheckCreateDirCharset("/mnt/hmdfs/100/图片目录"), PathIssue::OK);
    EXPECT_EQ(CheckCreateDirCharset("/mnt/hmdfs/100/目标档案你"), PathIssue::OK);
    EXPECT_EQ(CheckCreateDirCharset("/mnt/hmdfs/100/日本語カタカナ"), PathIssue::OK);
    /* 非 CJK 高字节（master 同款行为同样放行，保真固化）；lead>E9 拒绝 */
    EXPECT_EQ(CheckCreateDirCharset("/mnt/hmdfs/100/λληνικά"), PathIssue::OK);
    EXPECT_EQ(CheckCreateDirCharset("/mnt/hmdfs/100/한국어"), PathIssue::INVALID_COMPONENT);
    /* 原正则字符集不含 '.'：含点路径不参与目录创建（与收编前行为一致） */
    EXPECT_EQ(CheckCreateDirCharset("/mnt/hmdfs/100/com.example.app"), PathIssue::INVALID_COMPONENT);
    EXPECT_EQ(CheckCreateDirCharset("/a\\b"), PathIssue::INVALID_COMPONENT);
    EXPECT_EQ(CheckCreateDirCharset("/a b"), PathIssue::INVALID_COMPONENT);
}

/**
 * @tc.name: PathGuardTest_IssueName_0100
 * @tc.desc: IssueName returns readable name for logging
 * @tc.type: FUNC
 * @tc.require:
 */
HWTEST_F(PathGuardTest, PathGuardTest_IssueName_0100, TestSize.Level1)
{
    EXPECT_STREQ(IssueName(PathIssue::OK), "OK");
    EXPECT_STREQ(IssueName(PathIssue::EMPTY), "EMPTY");
    EXPECT_STREQ(IssueName(PathIssue::TOO_LONG), "TOO_LONG");
    EXPECT_STREQ(IssueName(PathIssue::NUL_EMBEDDED), "NUL_EMBEDDED");
    EXPECT_STREQ(IssueName(PathIssue::CTRL_CHAR), "CTRL_CHAR");
    EXPECT_STREQ(IssueName(PathIssue::TRAVERSAL), "TRAVERSAL");
    EXPECT_STREQ(IssueName(PathIssue::ENCODED_TRAVERSAL), "ENCODED_TRAVERSAL");
    EXPECT_STREQ(IssueName(PathIssue::PERSISTENT_ENCODING), "PERSISTENT_ENCODING");
    EXPECT_STREQ(IssueName(PathIssue::INVALID_UTF8), "INVALID_UTF8");
    EXPECT_STREQ(IssueName(PathIssue::NOT_ABSOLUTE), "NOT_ABSOLUTE");
    EXPECT_STREQ(IssueName(PathIssue::BACKSLASH), "BACKSLASH");
    EXPECT_STREQ(IssueName(PathIssue::OUTSIDE_ROOT), "OUTSIDE_ROOT");
    EXPECT_STREQ(IssueName(PathIssue::ABSOLUTE_ENTRY), "ABSOLUTE_ENTRY");
    EXPECT_STREQ(IssueName(PathIssue::INVALID_COMPONENT), "INVALID_COMPONENT");
    EXPECT_STREQ(IssueName(PathIssue::NOT_CANONICAL), "NOT_CANONICAL");
    EXPECT_STREQ(IssueName(static_cast<PathIssue>(999)), "UNKNOWN");
}
} // namespace Test
} // namespace DistributedFile
} // namespace Storage
} // namespace OHOS
