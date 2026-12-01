/*
 * Copyright (c) 2025 Huawei Device Co., Ltd.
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
#include "filesizeutils_fuzzer.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <string>

#include <fuzzer/FuzzedDataProvider.h>

#include "copy/file_size_utils.h"
#include "dfs_error.h"
#include "securec.h"

namespace OHOS {
using namespace OHOS::Storage::DistributedFile;
using namespace std;

constexpr const char *FUZZ_ROOT = "/data/test/fuzz_size_root";
constexpr const char *FUZZ_EMPTY_DIR = "/data/test/fuzz_size_root/empty_dir";
constexpr const char *FUZZ_FILE_DIR = "/data/test/fuzz_size_root/file_dir";
constexpr const char *FUZZ_SUB_DIR = "/data/test/fuzz_size_root/file_dir/sub_dir";
constexpr const char *FUZZ_FILE_IN_DIR = "/data/test/fuzz_size_root/file_dir/1.txt";
constexpr const char *FUZZ_LINK = "/data/test/fuzz_size_root/file_dir/link";
constexpr const char *FUZZ_REG_FILE = "/data/test/fuzz_size_root/regular_file";
constexpr const char *FUZZ_MISSING = "/data/test/fuzz_size_root/missing_path";

constexpr mode_t DIR_MODE = 0755;
constexpr mode_t FILE_MODE = 0644;

constexpr uint8_t MOD_PREPEND_FILE_SCHEME = 0x1;
constexpr uint8_t MOD_APPEND_NETWORKID = 0x2;
constexpr uint8_t MOD_APPEND_DOTDOT_SLASH = 0x4;
constexpr uint8_t MOD_PREPEND_ENCODED_DOTDOT = 0x8;
constexpr uint8_t MOD_PREPEND_DOUBLE_ENCODED_DOTDOT = 0x10;
constexpr uint8_t MOD_APPEND_TOKEN = 0x20;

constexpr uint8_t OP_GET_SIZE = 0;
constexpr uint8_t OP_IS_DIRECTORY_BY_URI = 1;
constexpr uint8_t OP_FILTER_FUNC = 2;
constexpr uint8_t OP_DELETER = 3;
constexpr uint8_t OP_GET_DIR_NAME_LIST = 4;
constexpr uint8_t OP_GET_FILE_SIZE = 5;
constexpr uint8_t OP_GET_DIR_SIZE = 6;
constexpr uint8_t OP_IS_FILE = 7;
constexpr uint8_t OP_IS_DIRECTORY_BY_PATH = 8;
constexpr uint8_t OP_GET_PATH_FROM_URI = 9;
constexpr uint8_t OP_GET_REAL_PATH = 10;
constexpr uint8_t OP_GET_REAL_URI = 11;
constexpr uint8_t OP_COUNT = 12;

constexpr size_t NAMELIST_CAPACITY = 2;
constexpr int32_t NAMELIST_DIRENT_NUM = 2;

struct BaseEntry {
    const char *path;
};

static const BaseEntry BASES[] = {
    {FUZZ_EMPTY_DIR},
    {FUZZ_FILE_DIR},
    {FUZZ_FILE_IN_DIR},
    {FUZZ_SUB_DIR},
    {FUZZ_LINK},
    {FUZZ_REG_FILE},
    {FUZZ_MISSING},
    {""},
};

static const char *g_tokens[] = {
    "../",
    "/..",
    "%2e",
    "%2E",
    "%252e",
    "%252E",
    "?networkid=abc",
    "file://",
    "%2e%2e%2f",
    "%252e%252e%252f",
    "%3F",
    "%20",
    "%2F",
    "%ff",
    "%ZZ",
    "/",
};

void EnsureOneDir(const char *p)
{
    if (p == nullptr || *p == '\0') {
        return;
    }
    mkdir(p, DIR_MODE);
}

void EnsureOneFile(const char *p)
{
    if (p == nullptr || *p == '\0') {
        return;
    }
    int fd = open(p, O_RDWR | O_CREAT, FILE_MODE);
    if (fd >= 0) {
        const char *content = "fuzz";
        (void)write(fd, content, strlen(content));
        (void)close(fd);
    }
}

void EnsureFuzzFixture()
{
    static bool initialized = false;
    if (initialized) {
        return;
    }
    EnsureOneDir(FUZZ_ROOT);
    EnsureOneDir(FUZZ_EMPTY_DIR);
    EnsureOneDir(FUZZ_FILE_DIR);
    EnsureOneDir(FUZZ_SUB_DIR);
    EnsureOneFile(FUZZ_FILE_IN_DIR);
    EnsureOneFile(FUZZ_REG_FILE);
    (void)symlink(FUZZ_FILE_IN_DIR, FUZZ_LINK);
    initialized = true;
}

std::string BuildUri(FuzzedDataProvider &p)
{
    constexpr size_t baseCount = sizeof(BASES) / sizeof(BASES[0]);
    constexpr size_t tokenCount = sizeof(g_tokens) / sizeof(g_tokens[0]);
    uint8_t baseIdx = p.ConsumeIntegral<uint8_t>() % baseCount;
    std::string uri = BASES[baseIdx].path;

    uint8_t mods = p.ConsumeIntegral<uint8_t>();
    if (mods & MOD_PREPEND_FILE_SCHEME) {
        uri = std::string("file://") + uri;
    }
    if (mods & MOD_APPEND_NETWORKID) {
        uri += "?networkid=abc";
    }
    if (mods & MOD_APPEND_DOTDOT_SLASH) {
        uri += "/../";
    }
    if (mods & MOD_PREPEND_ENCODED_DOTDOT) {
        uri = std::string("%2e%2e%2f") + uri;
    }
    if (mods & MOD_PREPEND_DOUBLE_ENCODED_DOTDOT) {
        uri = std::string("%252e%252e%252f") + uri;
    }
    if (mods & MOD_APPEND_TOKEN) {
        uint8_t ti = p.ConsumeIntegral<uint8_t>() % tokenCount;
        uri += g_tokens[ti];
    }
    return uri;
}

std::string BuildPath(FuzzedDataProvider &p)
{
    constexpr size_t BASE_COUNT = sizeof(BASES) / sizeof(BASES[0]);
    uint8_t baseIdx = p.ConsumeIntegral<uint8_t>() % BASE_COUNT;
    return BASES[baseIdx].path;
}

std::string BuildRaw(FuzzedDataProvider &p)
{
    return p.ConsumeRemainingBytesAsString();
}

void FuzzGetSize(FuzzedDataProvider &p)
{
    std::string uri = BuildUri(p);
    bool isSrcUri = p.ConsumeBool();
    uint64_t size = 0;
    (void)FileSizeUtils::GetSize(uri, isSrcUri, size);
}

void FuzzIsDirectoryByUri(FuzzedDataProvider &p)
{
    std::string uri = BuildUri(p);
    bool isSrcUri = p.ConsumeBool();
    bool isDir = false;
    (void)FileSizeUtils::IsDirectory(uri, isSrcUri, isDir);
}

void FuzzFilterFunc(FuzzedDataProvider &p)
{
    std::string raw = BuildRaw(p);
    struct dirent entry;
    (void)memset_s(&entry, sizeof(entry), 0, sizeof(entry));
    size_t copyLen = raw.size();
    if (copyLen >= sizeof(entry.d_name)) {
        copyLen = sizeof(entry.d_name) - 1;
    }
    if (memcpy_s(entry.d_name, sizeof(entry.d_name), raw.c_str(), copyLen) != EOK) {
        return;
    }
    entry.d_name[copyLen] = '\0';
    (void)FileSizeUtils::FilterFunc(&entry);
}

void FuzzDeleter(FuzzedDataProvider &p)
{
    std::string raw = BuildRaw(p);
    NameList *arg = new (std::nothrow) NameList();
    if (arg == nullptr) {
        return;
    }
    arg->namelist = static_cast<struct dirent **>(calloc(NAMELIST_CAPACITY, sizeof(struct dirent *)));
    if (arg->namelist == nullptr) {
        delete arg;
        return;
    }
    arg->namelist[0] = static_cast<struct dirent *>(calloc(1, sizeof(struct dirent)));
    arg->namelist[1] = nullptr;
    if (arg->namelist[0] != nullptr) {
        size_t copyLen = raw.size();
        if (copyLen >= sizeof(arg->namelist[0]->d_name)) {
            copyLen = sizeof(arg->namelist[0]->d_name) - 1;
        }
        if (memcpy_s(arg->namelist[0]->d_name, sizeof(arg->namelist[0]->d_name), raw.c_str(), copyLen) == EOK) {
            arg->namelist[0]->d_name[copyLen] = '\0';
        }
    }
    arg->direntNum = NAMELIST_DIRENT_NUM;
    FileSizeUtils::Deleter(arg);
}

void FuzzGetDirNameList(FuzzedDataProvider &p)
{
    std::string path = BuildPath(p);
    auto ptr = FileSizeUtils::GetDirNameList(path);
    (void)ptr;
}

void FuzzGetFileSize(FuzzedDataProvider &p)
{
    std::string path = BuildPath(p);
    uint64_t size = 0;
    (void)FileSizeUtils::GetFileSize(path, size);
}

void FuzzGetDirSize(FuzzedDataProvider &p)
{
    std::string path = BuildPath(p);
    uint64_t size = 0;
    (void)FileSizeUtils::GetDirSize(path, size);
}

void FuzzIsFile(FuzzedDataProvider &p)
{
    std::string path = BuildPath(p);
    bool result = false;
    (void)FileSizeUtils::IsFile(path, result);
}

void FuzzIsDirectoryByPath(FuzzedDataProvider &p)
{
    std::string path = BuildPath(p);
    bool result = false;
    (void)FileSizeUtils::IsDirectory(path, result);
}

void FuzzGetPathFromUri(FuzzedDataProvider &p)
{
    std::string uri = BuildUri(p);
    bool isSrcUri = p.ConsumeBool();
    (void)FileSizeUtils::GetPathFromUri(uri, isSrcUri);
}

void FuzzGetRealPath(FuzzedDataProvider &p)
{
    std::string raw = BuildRaw(p);
    (void)FileSizeUtils::GetRealPath(raw);
}

void FuzzGetRealUri(FuzzedDataProvider &p)
{
    std::string raw = BuildRaw(p);
    (void)FileSizeUtils::GetRealUri(raw);
}

void DoFuzz(const uint8_t *data, size_t size)
{
    if (data == nullptr || size < 1) {
        return;
    }
    EnsureFuzzFixture();

    FuzzedDataProvider provider(data, size);
    uint8_t op = provider.ConsumeIntegral<uint8_t>();

    switch (op % OP_COUNT) {
        case OP_GET_SIZE:
            FuzzGetSize(provider);
            break;
        case OP_IS_DIRECTORY_BY_URI:
            FuzzIsDirectoryByUri(provider);
            break;
        case OP_FILTER_FUNC:
            FuzzFilterFunc(provider);
            break;
        case OP_DELETER:
            FuzzDeleter(provider);
            break;
        case OP_GET_DIR_NAME_LIST:
            FuzzGetDirNameList(provider);
            break;
        case OP_GET_FILE_SIZE:
            FuzzGetFileSize(provider);
            break;
        case OP_GET_DIR_SIZE:
            FuzzGetDirSize(provider);
            break;
        case OP_IS_FILE:
            FuzzIsFile(provider);
            break;
        case OP_IS_DIRECTORY_BY_PATH:
            FuzzIsDirectoryByPath(provider);
            break;
        case OP_GET_PATH_FROM_URI:
            FuzzGetPathFromUri(provider);
            break;
        case OP_GET_REAL_PATH:
            FuzzGetRealPath(provider);
            break;
        case OP_GET_REAL_URI:
            FuzzGetRealUri(provider);
            break;
        default:
            break;
    }
}
} // namespace OHOS

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    OHOS::DoFuzz(data, size);
    return 0;
}
