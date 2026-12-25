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

#ifdef SUPPORT_CLOUD_DISK_SERVICE
#include "placeholder_statistic.h"

#include <cinttypes>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

#include "cloud_file_fault_event.h"
#include "dfs_error.h"
#include "hisysevent.h"
#include "nlohmann/json.hpp"
#include "utils_log.h"

namespace OHOS::FileManagement::CloudFile {
namespace {
const std::string PLACEHOLDER_STAT_DIR = "/data/service/el1/public/cloudfile/cloud_data_statistic";
const std::string PLACEHOLDER_STAT_PATH = PLACEHOLDER_STAT_DIR + "/cloud_disk_placeholder_stat";
constexpr uint32_t BUNDLE_NAMES_ROW_INDEX = 0;
constexpr uint32_t OPERATION_STAT_ROW_INDEX = 1;
constexpr uint32_t SYNC_ROOT_STAT_ROW_INDEX = 2;
constexpr size_t MAX_STAT_STRING_LENGTH = 200;
constexpr char SYNC_ROOT_PATH_PREFIX[] = "/storage/Users/currentUser/";

#define THIRD_DISK_EVENT(eventName, type, ...) \
    HiSysEventWrite(HiviewDFX::HiSysEvent::Domain::FILEMANAGEMENT, eventName, type, ##__VA_ARGS__)
} // namespace

CloudDiskPlaceholderStat &CloudDiskPlaceholderStat::GetInstance()
{
    static CloudDiskPlaceholderStat instance_;
    return instance_;
}

CloudDiskPlaceholderStat::CloudDiskPlaceholderStat()
{
}

void CloudDiskPlaceholderStat::RecordBundleName(const std::string &bundleName)
{
    if (bundleName.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    stat_.bundleNames.insert(bundleName);
}

void CloudDiskPlaceholderStat::RecordResult(PlaceholderStatOp op, bool success, const std::string &bundleName)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!bundleName.empty()) {
        stat_.bundleNames.insert(bundleName);
    }
    switch (op) {
        case PlaceholderStatOp::HYDRATE:
            success ? stat_.hydrateSucc++ : stat_.hydrateFail++;
            break;
        case PlaceholderStatOp::DEHYDRATE:
            success ? stat_.dehydrateSucc++ : stat_.dehydrateFail++;
            break;
        case PlaceholderStatOp::CONVERT_TO_FILE:
            success ? stat_.convertToFileSucc++ : stat_.convertToFileFail++;
            break;
        case PlaceholderStatOp::CONVERT_TO_PLACEHOLDER:
            success ? stat_.convertToPlaceholderSucc++ : stat_.convertToPlaceholderFail++;
            break;
        case PlaceholderStatOp::CREATE_PLACEHOLDER:
            success ? stat_.createPlaceholderSucc++ : stat_.createPlaceholderFail++;
            break;
        default:
            LOGE("invalid placeholder stat op: %{public}d", static_cast<int>(op));
            break;
    }
}

void CloudDiskPlaceholderStat::AddSyncRoot(const std::string &syncFolderPath)
{
    std::lock_guard<std::mutex> lock(mutex_);
    stat_.syncRootIds.insert(syncFolderPath);
}

void CloudDiskPlaceholderStat::RemoveSyncRoot(const std::string &syncFolderPath)
{
    std::lock_guard<std::mutex> lock(mutex_);
    stat_.syncRootIds.erase(syncFolderPath);
}

void CloudDiskPlaceholderStat::MergeStat(const CloudDiskPlaceholderStatInfo &info)
{
    stat_.hydrateSucc += info.hydrateSucc;
    stat_.hydrateFail += info.hydrateFail;
    stat_.dehydrateSucc += info.dehydrateSucc;
    stat_.dehydrateFail += info.dehydrateFail;
    stat_.convertToFileSucc += info.convertToFileSucc;
    stat_.convertToFileFail += info.convertToFileFail;
    stat_.convertToPlaceholderSucc += info.convertToPlaceholderSucc;
    stat_.convertToPlaceholderFail += info.convertToPlaceholderFail;
    stat_.createPlaceholderSucc += info.createPlaceholderSucc;
    stat_.createPlaceholderFail += info.createPlaceholderFail;
    stat_.bundleNames.insert(info.bundleNames.begin(), info.bundleNames.end());
    stat_.syncRootIds.insert(info.syncRootIds.begin(), info.syncRootIds.end());
}

CloudDiskPlaceholderStatInfo CloudDiskPlaceholderStat::ReadVecStatFromLocal()
{
    CloudDiskPlaceholderStatInfo tmpStat;
    std::ifstream localData(PLACEHOLDER_STAT_PATH);
    if (!localData) {
        LOGE("read local stat file failed, path: %{private}s", PLACEHOLDER_STAT_PATH.c_str());
        return tmpStat;
    }
    uint32_t rowCount = 0;
    std::string line;
    while (std::getline(localData, line)) {
        LOGD("read line: %{public}s", line.c_str());
        if (rowCount == BUNDLE_NAMES_ROW_INDEX) {
            std::istringstream iss(line);
            std::string bundleName;
            while (iss >> bundleName) {
                tmpStat.bundleNames.insert(bundleName);
            }
        } else if (rowCount == OPERATION_STAT_ROW_INDEX) {
            std::istringstream iss(line);
            iss >> tmpStat.hydrateSucc >> tmpStat.hydrateFail >> tmpStat.dehydrateSucc >> tmpStat.dehydrateFail
                >> tmpStat.convertToFileSucc >> tmpStat.convertToFileFail
                >> tmpStat.convertToPlaceholderSucc >> tmpStat.convertToPlaceholderFail;
            iss >> tmpStat.createPlaceholderSucc >> tmpStat.createPlaceholderFail;
        } else if (rowCount == SYNC_ROOT_STAT_ROW_INDEX) {
            std::istringstream iss(line);
            uint64_t syncRootCount = 0;
            iss >> syncRootCount;
            std::string syncRootPath;
            while (iss >> syncRootPath) {
                tmpStat.syncRootIds.insert(syncRootPath);
            }
        }
        rowCount++;
    }
    return tmpStat;
}

void CloudDiskPlaceholderStat::ClearStat()
{
    // Keep known provider identities across flushes while the service remains alive.
    stat_.hydrateSucc = 0;
    stat_.hydrateFail = 0;
    stat_.dehydrateSucc = 0;
    stat_.dehydrateFail = 0;
    stat_.convertToFileSucc = 0;
    stat_.convertToFileFail = 0;
    stat_.convertToPlaceholderSucc = 0;
    stat_.convertToPlaceholderFail = 0;
    stat_.createPlaceholderSucc = 0;
    stat_.createPlaceholderFail = 0;
}

bool CloudDiskPlaceholderStat::WriteStatToFile()
{
    std::ofstream localData(PLACEHOLDER_STAT_PATH, std::ios::trunc);
    if (!localData.is_open()) {
        LOGE("open local data file failed");
        return false;
    }
    for (const auto &bundleName : stat_.bundleNames) {
        localData << bundleName << " ";
    }
    localData << std::endl;
    localData << stat_.hydrateSucc << " " << stat_.hydrateFail << " "
              << stat_.dehydrateSucc << " " << stat_.dehydrateFail << " "
              << stat_.convertToFileSucc << " " << stat_.convertToFileFail << " "
              << stat_.convertToPlaceholderSucc << " " << stat_.convertToPlaceholderFail << " "
              << stat_.createPlaceholderSucc << " " << stat_.createPlaceholderFail << std::endl;
    localData << stat_.syncRootIds.size();
    for (const auto &syncRootPath : stat_.syncRootIds) {
        localData << " " << syncRootPath;
    }
    localData << std::endl;
    localData.close();
    return localData.good() || localData.eof();
}

void CloudDiskPlaceholderStat::OutputToFile()
{
    if (access(PLACEHOLDER_STAT_DIR.c_str(), F_OK) != 0) {
        LOGE("placeholder statistic dir not exist, errno: %{public}d", errno);
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    CloudDiskPlaceholderStatInfo tmpInfo = ReadVecStatFromLocal();
    LOGD("bundleNames:%{public}zu, hydrateSucc:%{public}" PRIu64 ", hydrateFail:%{public}" PRIu64
        ", dehydrateSucc:%{public}" PRIu64 ", dehydrateFail:%{public}" PRIu64 ", syncRootIds:%{public}zu",
        tmpInfo.bundleNames.size(), tmpInfo.hydrateSucc, tmpInfo.hydrateFail,
        tmpInfo.dehydrateSucc, tmpInfo.dehydrateFail, tmpInfo.syncRootIds.size());
    MergeStat(tmpInfo);
    if (WriteStatToFile()) {
        ClearStat();
    }
}

int32_t CloudDiskPlaceholderStat::ReportStat(const CloudDiskPlaceholderStatInfo &info)
{
    std::string bundleNames;
    for (const auto &bundleName : info.bundleNames) {
        if (!bundleNames.empty()) {
            bundleNames += ",";
        }
        bundleNames += bundleName;
    }
    nlohmann::json bundleNameValues = nlohmann::json::array();
    for (const auto &bundleName : info.bundleNames) {
        bundleNameValues.push_back(bundleName.substr(0, MAX_STAT_STRING_LENGTH));
    }
    nlohmann::json syncRootPaths = nlohmann::json::array();
    for (const auto &path : info.syncRootIds) {
        constexpr size_t prefixLength = sizeof(SYNC_ROOT_PATH_PREFIX) - 1;
        size_t offset = path.compare(0, prefixLength, SYNC_ROOT_PATH_PREFIX) == 0 ? prefixLength : 0;
        syncRootPaths.push_back(path.substr(offset, MAX_STAT_STRING_LENGTH));
    }
    // Value order: kind, version, bundleNames, hydrateSucc/Fail, dehydrateSucc/Fail,
    // convertToFileSucc/Fail, convertToPlaceholderSucc/Fail, createPlaceholderSucc/Fail,
    // syncRootIds.size(), syncRootPaths.
    nlohmann::json message = nlohmann::json::array({
        "PlaceholderStat", 1, bundleNameValues,
        info.hydrateSucc, info.hydrateFail, info.dehydrateSucc, info.dehydrateFail,
        info.convertToFileSucc, info.convertToFileFail,
        info.convertToPlaceholderSucc, info.convertToPlaceholderFail,
        info.createPlaceholderSucc, info.createPlaceholderFail,
        info.syncRootIds.size(), syncRootPaths
    });
    return THIRD_DISK_EVENT("CLOUD_FILE_SYNC_FAULT", HiviewDFX::HiSysEvent::EventType::FAULT,
        "bundle_name", bundleNames.substr(0, MAX_STAT_STRING_LENGTH),
        "fault_scenario", static_cast<uint32_t>(FaultScenarioCode::CLOUD_PLACEHOLDER_STAT),
        "fault_type", static_cast<uint32_t>(FaultType::TRIGGER_INTERN),
        "fault_error_code", E_OK,
        "function_name", std::string(__FUNCTION__),
        "message", message.dump(-1, ' ', false, nlohmann::detail::error_handler_t::ignore));
}

void CloudDiskPlaceholderStat::Report()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (access(PLACEHOLDER_STAT_PATH.c_str(), F_OK) != 0) {
        LOGI("no local stat file to report");
        return;
    }
    CloudDiskPlaceholderStatInfo info = ReadVecStatFromLocal();
    int32_t ret = ReportStat(info);
    if (ret != E_OK) {
        LOGE("report placeholder stat failed, ret: %{public}d", ret);
        return;
    }
    if (unlink(PLACEHOLDER_STAT_PATH.c_str()) != 0) {
        LOGE("delete local stat file failed, errno: %{public}d", errno);
    }
}

PlaceholderOpStatRecorder::PlaceholderOpStatRecorder(PlaceholderStatOp op, const std::string &bundleName)
    : op_(op), bundleName_(bundleName)
{
}

PlaceholderOpStatRecorder::~PlaceholderOpStatRecorder()
{
    CloudDiskPlaceholderStat::GetInstance().RecordResult(op_, resultSet_ && ret_ == E_OK, bundleName_);
}

void PlaceholderOpStatRecorder::SetResult(int32_t ret)
{
    ret_ = ret;
    resultSet_ = true;
}
} // namespace OHOS::FileManagement::CloudFile
#endif
