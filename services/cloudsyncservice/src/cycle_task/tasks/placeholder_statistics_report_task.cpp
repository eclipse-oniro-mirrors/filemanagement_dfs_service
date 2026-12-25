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
#include "placeholder_statistics_report_task.h"

#include "placeholder_statistic.h"
#include "utils_log.h"

namespace OHOS::FileManagement::CloudSync {
PlaceholderStatisticsReportTask::PlaceholderStatisticsReportTask(
    std::shared_ptr<CloudFile::DataSyncManager> dataSyncManager)
    : CycleTask("placeholder_statistics_report_task", {"clouddisk_placeholder"}, ONE_DAY, dataSyncManager)
{
    runTaskForSwitchOff_ = true;
}

int32_t PlaceholderStatisticsReportTask::RunTaskForBundle(int32_t userId, std::string bundleName)
{
    LOGI("report placeholder statistics, userId: %{public}d, bundleName: %{public}s", userId, bundleName.c_str());
    CloudFile::CloudDiskPlaceholderStat::GetInstance().Report();
    return E_OK;
}
} // namespace OHOS::FileManagement::CloudSync
#endif
