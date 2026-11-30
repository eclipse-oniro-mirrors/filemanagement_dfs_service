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
#include <cstring>
#include <dirent.h>
#include <string>

#include <fuzzer/FuzzedDataProvider.h>

#include "copy/file_size_utils.h"
#include "dfs_error.h"
#include "securec.h"

namespace OHOS {
using namespace OHOS::Storage::DistributedFile;
using namespace std;

constexpr size_t MIN_DATA_LEN = 1;

void FuzzGetSize(const std::string &str, bool isSrcUri)
{
    uint64_t size = 0;
    FileSizeUtils::GetSize(str, isSrcUri, size);
}

void FuzzIsDirectoryByUri(const std::string &str, bool isSrcUri)
{
    bool isDirectory = false;
    FileSizeUtils::IsDirectory(str, isSrcUri, isDirectory);
}

void FuzzFilterFunc(const std::string &str)
{
    struct dirent entry;
    (void)memset_s(&entry, sizeof(entry), 0, sizeof(entry));
    size_t copyLen = str.size();
    if (copyLen >= sizeof(entry.d_name)) {
        copyLen = sizeof(entry.d_name) - 1;
    }
    if (memcpy_s(entry.d_name, sizeof(entry.d_name), str.c_str(), copyLen) != EOK) {
        return;
    }
    entry.d_name[copyLen] = '\0';
    FileSizeUtils::FilterFunc(&entry);
}

void FuzzDeleter(const std::string &str)
{
    NameList *arg = new (std::nothrow) NameList();
    if (arg == nullptr) {
        return;
    }
    arg->namelist = new (std::nothrow) struct dirent *[2];
    if (arg->namelist == nullptr) {
        delete arg;
        return;
    }
    arg->namelist[0] = new (std::nothrow) struct dirent();
    arg->namelist[1] = nullptr;
    if (arg->namelist[0] != nullptr) {
        (void)memset_s(arg->namelist[0], sizeof(struct dirent), 0, sizeof(struct dirent));
        size_t copyLen = str.size();
        if (copyLen >= sizeof(arg->namelist[0]->d_name)) {
            copyLen = sizeof(arg->namelist[0]->d_name) - 1;
        }
        if (memcpy_s(arg->namelist[0]->d_name, sizeof(arg->namelist[0]->d_name), str.c_str(), copyLen) == EOK) {
            arg->namelist[0]->d_name[copyLen] = '\0';
        }
    }
    arg->direntNum = 2;
    FileSizeUtils::Deleter(arg);
}

void FuzzGetDirNameList(const std::string &str)
{
    auto ptr = FileSizeUtils::GetDirNameList(str);
    (void)ptr;
}

void FuzzGetFileSize(const std::string &str)
{
    uint64_t size = 0;
    FileSizeUtils::GetFileSize(str, size);
}

void FuzzGetDirSize(const std::string &str)
{
    uint64_t size = 0;
    FileSizeUtils::GetDirSize(str, size);
}

void FuzzIsFile(const std::string &str)
{
    bool result = false;
    FileSizeUtils::IsFile(str, result);
}

void FuzzIsDirectoryByPath(const std::string &str)
{
    bool result = false;
    FileSizeUtils::IsDirectory(str, result);
}

void FuzzGetPathFromUri(const std::string &str, bool isSrcUri)
{
    (void)FileSizeUtils::GetPathFromUri(str, isSrcUri);
}

void FuzzGetRealPath(const std::string &str)
{
    (void)FileSizeUtils::GetRealPath(str);
}

void FuzzGetRealUri(const std::string &str)
{
    (void)FileSizeUtils::GetRealUri(str);
}

void DoFuzz(const uint8_t *data, size_t size)
{
    if (data == nullptr || size < MIN_DATA_LEN) {
        return;
    }
    FuzzedDataProvider provider(data, size);
    uint8_t op = provider.ConsumeIntegral<uint8_t>();
    bool isSrcUri = provider.ConsumeBool();
    std::string str = provider.ConsumeRemainingBytesAsString();

    switch (op % 12) {
        case 0:
            FuzzGetSize(str, isSrcUri);
            break;
        case 1:
            FuzzIsDirectoryByUri(str, isSrcUri);
            break;
        case 2:
            FuzzFilterFunc(str);
            break;
        case 3:
            FuzzDeleter(str);
            break;
        case 4:
            FuzzGetDirNameList(str);
            break;
        case 5:
            FuzzGetFileSize(str);
            break;
        case 6:
            FuzzGetDirSize(str);
            break;
        case 7:
            FuzzIsFile(str);
            break;
        case 8:
            FuzzIsDirectoryByPath(str);
            break;
        case 9:
            FuzzGetPathFromUri(str, isSrcUri);
            break;
        case 10:
            FuzzGetRealPath(str);
            break;
        case 11:
            FuzzGetRealUri(str);
            break;
        default:
            break;
    }
}
} // namespace OHOS

/* Fuzzer entry point */
extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    OHOS::DoFuzz(data, size);
    return 0;
}
