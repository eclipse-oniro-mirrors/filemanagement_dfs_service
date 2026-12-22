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

#ifndef OHOS_FILEMGMT_CLOUD_DISK_PLACEHOLDER_STATISTIC_H
#define OHOS_FILEMGMT_CLOUD_DISK_PLACEHOLDER_STATISTIC_H

#ifdef SUPPORT_CLOUD_DISK_SERVICE
#include <cstdint>
#include <mutex>
#include <set>
#include <string>

#include "nocopyable.h"

namespace OHOS::FileManagement::CloudFile {

enum class PlaceholderStatOp : uint32_t {
    HYDRATE = 0,
    DEHYDRATE = 1,
    CONVERT_TO_FILE = 2, // convert placeholder to file
    CONVERT_TO_PLACEHOLDER = 3, // convert file to placeholder
    CREATE_PLACEHOLDER = 4,
};

struct CloudDiskPlaceholderStatInfo {
    std::set<std::string> bundleNames;
    uint64_t hydrateSucc {0};
    uint64_t hydrateFail {0};
    uint64_t dehydrateSucc {0};
    uint64_t dehydrateFail {0};
    uint64_t convertToFileSucc {0};
    uint64_t convertToFileFail {0};
    uint64_t convertToPlaceholderSucc {0};
    uint64_t convertToPlaceholderFail {0};
    uint64_t createPlaceholderSucc {0};
    uint64_t createPlaceholderFail {0};
    std::set<std::string> syncRootIds;
};

class CloudDiskPlaceholderStat final : public NoCopyable {
public:
    static CloudDiskPlaceholderStat &GetInstance();

    void RecordResult(PlaceholderStatOp op, bool success, const std::string &bundleName);
    void AddSyncRoot(const std::string &syncFolderPath);
    void RemoveSyncRoot(const std::string &syncFolderPath);
    void RecordBundleName(const std::string &bundleName);
    void OutputToFile();
    void Report();

private:
    CloudDiskPlaceholderStat();
    ~CloudDiskPlaceholderStat() = default;

    CloudDiskPlaceholderStatInfo ReadVecStatFromLocal();
    int32_t ReportStat(const CloudDiskPlaceholderStatInfo &info);
    void MergeStat(const CloudDiskPlaceholderStatInfo &info);
    bool WriteStatToFile();
    void ClearStat();

    CloudDiskPlaceholderStatInfo stat_;
    std::mutex mutex_;
};

class PlaceholderOpStatRecorder {
public:
    PlaceholderOpStatRecorder(PlaceholderStatOp op, const std::string &bundleName);
    ~PlaceholderOpStatRecorder();

    PlaceholderOpStatRecorder(const PlaceholderOpStatRecorder&) = delete;
    PlaceholderOpStatRecorder& operator=(const PlaceholderOpStatRecorder&) = delete;

    void SetResult(int32_t ret);

private:
    PlaceholderStatOp op_;
    std::string bundleName_;
    int32_t ret_ {0};
    bool resultSet_ {false};
};
} // namespace OHOS::FileManagement::CloudFile
#endif
#endif // OHOS_FILEMGMT_CLOUD_DISK_PLACEHOLDER_STATISTIC_H
