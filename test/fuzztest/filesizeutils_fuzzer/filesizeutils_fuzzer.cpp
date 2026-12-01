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

static const char *TOKENS[] = {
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
    uint8_t baseIdx = p.ConsumeIntegral<uint8_t>() % (sizeof(BASES) / sizeof(BASES[0]));
    std::string uri = BASES[baseIdx].path;

    uint8_t mods = p.ConsumeIntegral<uint8_t>();
    if (mods & 0x1) {
        uri = std::string("file://") + uri;
    }
    if (mods & 0x2) {
        uri += "?networkid=abc";
    }
    if (mods & 0x4) {
        uri += "/../";
    }
    if (mods & 0x8) {
        uri = std::string("%2e%2e%2f") + uri;
    }
    if (mods & 0x10) {
        uri = std::string("%252e%252e%252f") + uri;
    }
    if (mods & 0x20) {
        uint8_t ti = p.ConsumeIntegral<uint8_t>() % (sizeof(TOKENS) / sizeof(TOKENS[0]));
        uri += TOKENS[ti];
    }
    return uri;
}

std::string BuildPath(FuzzedDataProvider &p)
{
    uint8_t baseIdx = p.ConsumeIntegral<uint8_t>() % (sizeof(BASES) / sizeof(BASES[0]));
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
    arg->namelist = static_cast<struct dirent **>(calloc(2, sizeof(struct dirent *)));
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
    arg->direntNum = 2;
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

    switch (op % 12) {
        case 0:
            FuzzGetSize(provider);
            break;
        case 1:
            FuzzIsDirectoryByUri(provider);
            break;
        case 2:
            FuzzFilterFunc(provider);
            break;
        case 3:
            FuzzDeleter(provider);
            break;
        case 4:
            FuzzGetDirNameList(provider);
            break;
        case 5:
            FuzzGetFileSize(provider);
            break;
        case 6:
            FuzzGetDirSize(provider);
            break;
        case 7:
            FuzzIsFile(provider);
            break;
        case 8:
            FuzzIsDirectoryByPath(provider);
            break;
        case 9:
            FuzzGetPathFromUri(provider);
            break;
        case 10:
            FuzzGetRealPath(provider);
            break;
        case 11:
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
