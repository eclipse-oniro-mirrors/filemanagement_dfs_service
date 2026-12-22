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

#include "dfs_error.h"

namespace OHOS::FileManagement::CloudFile {
CloudDiskPlaceholderStat &CloudDiskPlaceholderStat::GetInstance()
{
    static CloudDiskPlaceholderStat instance;
    return instance;
}

CloudDiskPlaceholderStat::CloudDiskPlaceholderStat()
{
}

void CloudDiskPlaceholderStat::RecordResult(PlaceholderStatOp, bool, const std::string &)
{
}

void CloudDiskPlaceholderStat::AddSyncRoot(const std::string &)
{
}

void CloudDiskPlaceholderStat::RemoveSyncRoot(const std::string &)
{
}

void CloudDiskPlaceholderStat::RecordBundleName(const std::string &)
{
}

void CloudDiskPlaceholderStat::OutputToFile()
{
}

void CloudDiskPlaceholderStat::Report()
{
}

CloudDiskPlaceholderStatInfo CloudDiskPlaceholderStat::ReadVecStatFromLocal()
{
    return {};
}

int32_t CloudDiskPlaceholderStat::ReportStat(const CloudDiskPlaceholderStatInfo &)
{
    return E_OK;
}

void CloudDiskPlaceholderStat::MergeStat(const CloudDiskPlaceholderStatInfo &)
{
}

bool CloudDiskPlaceholderStat::WriteStatToFile()
{
    return true;
}

void CloudDiskPlaceholderStat::ClearStat()
{
}

PlaceholderOpStatRecorder::PlaceholderOpStatRecorder(PlaceholderStatOp op, const std::string &bundleName)
    : op_(op), bundleName_(bundleName)
{
}

PlaceholderOpStatRecorder::~PlaceholderOpStatRecorder()
{
}

void PlaceholderOpStatRecorder::SetResult(int32_t)
{
}
} // namespace OHOS::FileManagement::CloudFile
#endif
