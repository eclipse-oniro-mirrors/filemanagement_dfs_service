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

#include "placeholder_task_manager.h"

#include <algorithm>
#include <cerrno>
#include <cinttypes>
#include <climits>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <iterator>
#include <limits>
#include <memory>
#include <set>
#include <sys/sendfile.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cloud_file_fault_event.h"
#include "cloud_disk_service_error.h"
#include "cloud_disk_service_utils.h"
#include "placeholder_callback_manager.h"
#include "placeholder_helper.h"
#include "placeholder_progress_manager.h"
#include "utils_directory.h"
#include "utils_log.h"

namespace OHOS::FileManagement::CloudDiskService {
namespace {
constexpr uint64_t INVALID_REQUEST_VALUE = 0;
constexpr uint64_t INITIAL_REQUEST_VALUE = 1;
constexpr size_t REQUEST_KEY_SIZE = sizeof(uint64_t);
constexpr size_t BITS_PER_BYTE = CHAR_BIT;
constexpr size_t MAX_CANCELLATION_RECORDS_PER_APP = 16;
constexpr size_t MAX_CANCELLATION_RECORDS_GLOBAL = 32;
constexpr size_t MAX_HYDRATION_RANGES = 1024;
constexpr auto HYDRATION_IDLE_TIMEOUT = std::chrono::minutes(5);
constexpr auto CANCELLATION_RECORD_TTL = std::chrono::seconds(60);

static_assert(CLOUD_DISK_MAX_ACTIVE_TASKS_PER_APP > 0);

bool IsValidPriority(CloudDiskHydratePriority priority)
{
    return priority >= CLOUD_DISK_HYDRATE_PRIORITY_LOW && priority <= CLOUD_DISK_HYDRATE_PRIORITY_HIGH;
}

int32_t ConvertHydrationTargetError(int32_t error)
{
    return error == ENOENT ? E_FILE_NOT_EXIST : ConvertErrnoToCloudDiskError(error);
}

int32_t ConvertHydrationStateError(int32_t error)
{
    if (error == EINVAL || error == ERANGE) {
        return E_INVALID_PLACEHOLDER_STATE;
    }
    return ConvertHydrationTargetError(error);
}

int32_t ConvertHydrationIoError(int32_t error)
{
    switch (error) {
        case ENOSPC:
        case EDQUOT:
            return E_NO_SPACE_LEFT;
        case EFBIG:
            return E_FILE_TOO_LARGE;
        case EACCES:
            return E_ACCES;
        case EPERM:
            return E_PERM;
        default:
            return E_TRY_AGAIN;
    }
}

#ifndef CLOUD_DISK_HYDRATION_TEMP_BASE
#define CLOUD_DISK_HYDRATION_TEMP_BASE "/data/service/el2"
#endif

constexpr char HYDRATION_TEMP_DIR_SUFFIX[] = "/clouddiskservice/hydrate_tmp";
constexpr mode_t HYDRATION_TEMP_DIR_MODE = 0711;
constexpr mode_t HYDRATION_TEMP_FILE_MODE = 0600;
constexpr uint64_t HYDRATION_COPY_CHUNK_SIZE = 4 * 1024 * 1024;

std::string GetHydrationTempDir(int32_t userId)
{
    return std::string(CLOUD_DISK_HYDRATION_TEMP_BASE) + "/" + std::to_string(userId) + HYDRATION_TEMP_DIR_SUFFIX;
}

std::string GetHydrationTempPath(int32_t userId, uint64_t deviceId, uint64_t inodeId)
{
    return GetHydrationTempDir(userId) + "/" + std::to_string(deviceId) + "_" + std::to_string(inodeId) + ".tmp";
}

int32_t OpenHydrationTempFile(int32_t userId, uint64_t deviceId, uint64_t inodeId, UniqueFd &tempFd,
                              std::string &tempPath)
{
    std::string tempDir = GetHydrationTempDir(userId);
    OHOS::Storage::DistributedFile::Utils::ForceCreateDirectory(tempDir, HYDRATION_TEMP_DIR_MODE);
    tempPath = GetHydrationTempPath(userId, deviceId, inodeId);
    UniqueFd fd(open(tempPath.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, HYDRATION_TEMP_FILE_MODE));
    if (fd < 0) {
        int32_t error = errno;
        LOGE("Open hydration temp file failed, path:%{private}s, errno:%{public}d", tempPath.c_str(), error);
        return ConvertHydrationIoError(error);
    }
    tempFd = std::move(fd);
    return E_OK;
}

int32_t WriteHydrationData(int32_t fd, const CallbackExecuteRequest &request)
{
    size_t writtenSize = 0;
    while (writtenSize < request.data.size()) {
        ssize_t written = pwrite(fd, request.data.data() + writtenSize, request.data.size() - writtenSize,
                                 static_cast<off_t>(request.offset + writtenSize));
        if (written < 0) {
            int32_t error = errno;
            if (error == EINTR) {
                continue;
            }
            LOGE("Write hydration data failed, offset:%{public}" PRIu64 ", size:%{public}" PRIu64
                 ", written:%{public}zu, errno:%{public}d",
                 request.offset, request.size, writtenSize, error);
            return ConvertHydrationIoError(error);
        }
        if (written == 0) {
            LOGE("Hydration write made no progress, offset:%{public}" PRIu64 ", size:%{public}" PRIu64
                 ", written:%{public}zu",
                 request.offset, request.size, writtenSize);
            return E_TRY_AGAIN;
        }
        writtenSize += static_cast<size_t>(written);
    }
    return E_OK;
}

bool ShouldKeepCancellationRecord(PlaceholderTaskCancelReason reason)
{
    return reason != PlaceholderTaskCancelReason::DISPATCH_FAILED &&
           reason != PlaceholderTaskCancelReason::USER_SWITCH && reason != PlaceholderTaskCancelReason::SERVICE_STOP;
}

void RestoreHydrationTimestamps(const std::shared_ptr<PlaceholderTaskRecord> &task)
{
    if (!task->timestampsSaved || task->outputFd < 0) {
        return;
    }
    struct timespec times[2] = {task->savedAtime, task->savedMtime};
    if (futimens(task->outputFd.Get(), times) < 0) {
        LOGW("Restore hydration timestamps failed, path:%{private}s, errno:%{public}d", task->hmdfsPath.c_str(),
            errno);
    }
}

// Copies the received bytes from the service-private temp file back to the target.
// This is the only operation during hydration that can move the target's timestamps;
// exits that may have written bytes restore the snapshot so a partial copy never
// leaks an mtime bump.
int32_t CopyHydrationTempToOutput(const std::shared_ptr<PlaceholderTaskRecord> &task)
{
    if (lseek(task->tempFd, 0, SEEK_SET) < 0 || lseek(task->outputFd, 0, SEEK_SET) < 0) {
        int32_t error = errno;
        LOGE("Reset offsets before copying hydration temp data failed, path:%{private}s, errno:%{public}d",
             task->tempPath.c_str(), error);
        return ConvertHydrationIoError(error);
    }
    uint64_t copiedSize = 0;
    while (copiedSize < task->tempSize) {
        size_t chunkSize =
            static_cast<size_t>(std::min<uint64_t>(HYDRATION_COPY_CHUNK_SIZE, task->tempSize - copiedSize));
        ssize_t sentSize = sendfile(task->outputFd, task->tempFd, nullptr, chunkSize);
        if (sentSize < 0) {
            int32_t error = errno;
            if (error == EINTR) {
                continue;
            }
            LOGE("Copy hydration temp data failed, path:%{private}s, errno:%{public}d", task->tempPath.c_str(),
                 error);
            RestoreHydrationTimestamps(task);
            return ConvertHydrationIoError(error);
        }
        if (sentSize == 0) {
            LOGE("Copy hydration temp data ended unexpectedly, path:%{private}s, copied:%{public}" PRIu64
                 ", expected:%{public}" PRIu64,
                 task->tempPath.c_str(), copiedSize, task->tempSize);
            RestoreHydrationTimestamps(task);
            return E_TRY_AGAIN;
        }
        copiedSize += static_cast<uint64_t>(sentSize);
    }
    RestoreHydrationTimestamps(task);
    return E_OK;
}

void RecordHydrationRange(const std::shared_ptr<PlaceholderTaskRecord> &task, uint64_t offset, uint64_t size)
{
    if (size == 0 || task->receivedRangesOverflow) {
        return;
    }
    uint64_t start = offset;
    uint64_t end = offset + size;
    auto &ranges = task->receivedRanges;
    auto it = ranges.lower_bound(start);
    if (it != ranges.begin()) {
        auto prev = std::prev(it);
        if (prev->second >= start) {
            start = prev->first;
            end = std::max(end, prev->second);
            it = ranges.erase(prev);
        }
    }
    while (it != ranges.end() && it->first <= end) {
        end = std::max(end, it->second);
        it = ranges.erase(it);
    }
    ranges.emplace(start, end);
    if (ranges.size() > MAX_HYDRATION_RANGES) {
        // Stop tracking instead of failing the write: the provider contract and Execute return
        // value stay unchanged, and an unverifiable final delivery simply keeps state 2.
        LOGW("Hydration range count exceeds limit, count:%{public}zu, path:%{private}s", ranges.size(),
             task->hmdfsPath.c_str());
        ranges.clear();
        task->receivedRangesOverflow = true;
    }
}

bool IsHydrationCoverageComplete(const std::shared_ptr<PlaceholderTaskRecord> &task, uint64_t logicalSize)
{
    if (task->receivedRangesOverflow) {
        return false;
    }
    if (logicalSize == 0) {
        return task->receivedRanges.empty();
    }
    if (task->receivedRanges.size() != 1) {
        return false;
    }
    const auto &range = *task->receivedRanges.begin();
    return range.first == 0 && range.second == logicalSize;
}

bool ShouldNotifyCancellation(PlaceholderTaskCancelReason reason)
{
    return reason == PlaceholderTaskCancelReason::USER_REQUEST || reason == PlaceholderTaskCancelReason::TIMEOUT ||
           reason == PlaceholderTaskCancelReason::INTERNAL_ERROR;
}

bool IsInvalidFetchDataRequest(const std::shared_ptr<PlaceholderTaskRecord> &task,
                               const CallbackExecuteRequest &request)
{
    constexpr uint64_t MAX_OFFSET = static_cast<uint64_t>(std::numeric_limits<off_t>::max());
    const bool invalidDataBounds = request.size != request.data.size() || request.size > MAX_EXECUTE_DATA_SIZE ||
                                   request.offset > request.totalSize ||
                                   request.size > request.totalSize - request.offset || request.offset > MAX_OFFSET ||
                                   request.size > MAX_OFFSET - request.offset;
    const bool invalidCompletion =
        (!request.isComplete && request.size == 0) ||
        (request.isComplete && request.totalSize != 0 && request.size == 0) ||
        (request.totalSize == 0 && (request.offset != 0 || request.size != 0 || !request.isComplete));
    const bool invalidTaskSize =
        task->cachedSize > request.totalSize || (task->totalSizeInitialized && task->totalSize != request.totalSize);
    return invalidDataBounds || invalidCompletion || invalidTaskSize;
}

using CanonicalPath = std::string;

int32_t ResolveHydrationPath(const std::string &syncRoot,
                             const std::string &path,
                             CanonicalPath &rootPath,
                             CanonicalPath &filePath)
{
    if (syncRoot.empty() || path.empty()) {
        return E_INVALID_ARG;
    }
    char resolvedRoot[PATH_MAX] = {'\0'};
    if (realpath(syncRoot.c_str(), resolvedRoot) == nullptr) {
        int32_t error = errno;
        LOGE("Resolve hydration root failed, errno:%{public}d", error);
        return ConvertErrnoToCloudDiskError(error);
    }
    rootPath = resolvedRoot;
    char resolvedFile[PATH_MAX] = {'\0'};
    if (realpath(path.c_str(), resolvedFile) == nullptr) {
        int32_t error = errno;
        LOGE("Resolve hydration target failed, errno:%{public}d", error);
        return ConvertHydrationTargetError(error);
    }
    filePath = resolvedFile;
    if (!IsPathInSyncFolder(rootPath, filePath)) {
        LOGE("Hydration path escapes sync folder");
        return E_INVALID_ARG;
    }
    return E_OK;
}

int32_t CheckHydrationState(int32_t fd)
{
    uint8_t state = PLACEHOLDER_STATE_NONE;
    int32_t ret = GetFilePlaceholderState(fd, state);
    if (ret != E_OK) {
        LOGE("Read placeholder state before hydration failed, errno:%{public}d", ret);
        return ConvertHydrationStateError(ret);
    }
    if (!IsValidPlaceholderState(state)) {
        LOGE("Invalid placeholder state before hydration, state:%{public}u", state);
        return E_INVALID_PLACEHOLDER_STATE;
    }
    if (state == PLACEHOLDER_STATE_NONE) {
        return E_NOT_A_PLACEHOLDER;
    }
    return state == PLACEHOLDER_STATE_FULLY_HYDRATED ? E_ALREADY_HYDRATED : E_OK;
}

void SetHydrateProgressContext(PlaceholderTaskRecord &task, const PlaceholderProgressContext &context)
{
    task.absolutePath = context.absolutePath.empty() ? task.syncFolder + "/" + task.filePath : context.absolutePath;
    task.hmdfsPath = context.hmdfsPath;
    task.mountSyncFolder = context.mountSyncFolder;
    task.userId = context.userId;
    task.owner = context.owner;
}

int32_t OpenCanonicalHydrationFile(const CanonicalPath &rootPath, const CanonicalPath &filePath, UniqueFd &fd)
{
    UniqueFd currentFd(open(rootPath.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (currentFd < 0) {
        int32_t error = errno;
        LOGE("Open hydration root failed, errno:%{public}d", error);
        return ConvertHydrationTargetError(error);
    }

    size_t start = rootPath == "/" ? 1 : rootPath.size() + 1;
    while (start < filePath.size()) {
        size_t end = filePath.find('/', start);
        bool isLast = end == std::string::npos;
        std::string component = filePath.substr(start, isLast ? end : end - start);
        int32_t flags = isLast ? O_RDWR | O_CLOEXEC | O_NOFOLLOW : O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;
        UniqueFd nextFd(openat(currentFd, component.c_str(), flags));
        if (nextFd < 0) {
            int32_t error = errno;
            LOGE("Open hydration path component failed, errno:%{public}d", error);
            return ConvertHydrationTargetError(error);
        }
        if (isLast) {
            fd = std::move(nextFd);
            return E_OK;
        }
        currentFd = std::move(nextFd);
        start = end + 1;
    }
    return E_INVALID_ARG;
}

int32_t OpenHydrationFile(const CanonicalPath &rootPath,
                          const CanonicalPath &filePath,
                          UniqueFd &fd,
                          HydrationFileMetadata &metadata)
{
    UniqueFd openedFd;
    int32_t ret = OpenCanonicalHydrationFile(rootPath, filePath, openedFd);
    if (ret != E_OK) {
        return ret;
    }
    struct stat fileStat {};
    if (fstat(openedFd, &fileStat) != 0) {
        int32_t error = errno;
        LOGE("Read hydration metadata failed, errno:%{public}d", error);
        return ConvertErrnoToCloudDiskError(error);
    }
    if (S_ISDIR(fileStat.st_mode) || fileStat.st_size < 0) {
        LOGE("Hydration target is a directory or has an invalid size");
        return E_INVALID_ARG;
    }
    ret = CheckHydrationState(openedFd);
    if (ret != E_OK) {
        return ret;
    }
    metadata.deviceId = static_cast<uint64_t>(fileStat.st_dev);
    metadata.inodeId = static_cast<uint64_t>(fileStat.st_ino);
    metadata.logicalSize = static_cast<uint64_t>(fileStat.st_size);
    metadata.savedAtime = fileStat.st_atim;
    metadata.savedMtime = fileStat.st_mtim;
    fd = std::move(openedFd);
    return E_OK;
}
} // namespace

int32_t OpenValidatedHydrationFile(const std::string &syncRoot,
                                   const std::string &path,
                                   UniqueFd &fd,
                                   HydrationFileMetadata &metadata)
{
    CanonicalPath rootPath{};
    CanonicalPath filePath{};
    int32_t ret = ResolveHydrationPath(syncRoot, path, rootPath, filePath);
    return ret == E_OK ? OpenHydrationFile(rootPath, filePath, fd, metadata) : ret;
}

PlaceholderTaskManager &PlaceholderTaskManager::GetInstance()
{
    static PlaceholderTaskManager instance;
    return instance;
}

PlaceholderTaskManager::TaskKey PlaceholderTaskManager::MakeTaskKey(
    const std::string &syncFolder,
    const std::string &filePath,
    uint32_t syncFolderIndex)
{
    return std::make_tuple(syncFolderIndex, syncFolder, filePath);
}

PlaceholderTaskManager::AppUserKey PlaceholderTaskManager::MakeAppUserKey(
    const std::string &bundleName, int32_t userId)
{
    return std::make_tuple(bundleName, userId);
}

size_t PlaceholderTaskManager::GetActiveCountLocked(const std::string &bundleName, int32_t userId) const
{
    auto item = activeByKey_.find(MakeAppUserKey(bundleName, userId));
    return item == activeByKey_.end() ? 0 : item->second;
}

void PlaceholderTaskManager::MarkTaskActiveLocked(const std::shared_ptr<PlaceholderTaskRecord> &task)
{
    std::lock_guard<std::mutex> lock(mapMutex_);
    auto item = taskMap_.find(task->reqKey);
    if (item == taskMap_.end() || item->second != task) {
        LOGE("Mark hydration task active failed: task not found");
        return;
    }
    if (task->activeSlotHeld) {
        return;
    }
    auto key = MakeAppUserKey(task->bundleName, task->userId);
    ++activeByKey_[key];
    task->activeSlotHeld = true;
    deadlineMap_[task->reqKey] = std::chrono::steady_clock::now() + HYDRATION_IDLE_TIMEOUT;
    deadlineCv_.notify_one();
}

void PlaceholderTaskManager::ReleaseActiveSlotLocked(PlaceholderTaskRecord &task)
{
    if (!task.activeSlotHeld) {
        return;
    }
    task.activeSlotHeld = false;
    auto key = MakeAppUserKey(task.bundleName, task.userId);
    auto activeItem = activeByKey_.find(key);
    if (activeItem == activeByKey_.end() || activeItem->second == 0) {
        LOGE("Hydration active count bookkeeping mismatch");
        return;
    }
    --activeItem->second;
    if (activeItem->second == 0) {
        activeByKey_.erase(activeItem);
    }
}

void PlaceholderTaskManager::LogQueueSummaryLocked(const char *reason)
{
    if (taskMap_.empty()) {
        return;
    }
    size_t pendingCount = 0;
    size_t activeCount = 0;
    std::set<AppUserKey> pendingKeys;
    for (const auto &[_, task] : taskMap_) {
        if (task->state.load() == PlaceholderTaskState::PENDING) {
            ++pendingCount;
            pendingKeys.insert(MakeAppUserKey(task->bundleName, task->userId));
        }
    }
    for (const auto &[_, count] : activeByKey_) {
        activeCount += count;
    }
    LOGI("Hydration queue summary, reason:%{public}s, active:%{public}zu, pending:%{public}zu, "
         "activeKeys:%{public}zu, pendingKeys:%{public}zu",
         reason == nullptr ? "unknown" : reason, activeCount, pendingCount, activeByKey_.size(), pendingKeys.size());
}

void PlaceholderTaskManager::StartScheduler()
{
    {
        std::lock_guard<std::mutex> lifecycleLock(lifecycleMutex_);
        std::lock_guard<std::mutex> lock(mapMutex_);
        if (running_) {
            return;
        }
        running_ = true;
        stopping_ = false;
        monitorHandles_.emplace_back(ffrt::submit_h([this] { DeadlineLoop(); }));
    }
    ScheduleDispatch();
}

void PlaceholderTaskManager::StopScheduler()
{
    std::lock_guard<std::mutex> lifecycleLock(lifecycleMutex_);
    std::vector<ffrt::task_handle> monitorHandles;
    std::vector<std::shared_ptr<PlaceholderTaskRecord>> tasks;
    {
        std::lock_guard<std::mutex> lock(mapMutex_);
        running_ = false;
        stopping_ = true;
        LogQueueSummaryLocked("StopScheduler");
        for (const auto &[_, task] : taskMap_) {
            tasks.push_back(task);
        }
        monitorHandles.swap(monitorHandles_);
    }
    deadlineCv_.notify_all();
    for (const auto &task : tasks) {
        std::lock_guard<std::mutex> lock(task->mutex);
        CancelTaskRecordLocked(task, PlaceholderTaskCancelReason::SERVICE_STOP);
    }
    auto dispatchBarrier = dispatchQueue_.submit_h([] {});
    dispatchQueue_.wait(dispatchBarrier);
    for (const auto &handle : monitorHandles) {
        ffrt::wait({handle});
    }
    std::lock_guard<std::mutex> lock(mapMutex_);
    deadlineMap_.clear();
    taskKeyIndex_.clear();
    unregisteringFolders_.clear();
    activeByKey_.clear();
    cancellationRecordMap_.clear();
    cancellationOrder_.clear();
    dispatchScheduled_ = false;
    stopping_ = false;
}

PlaceholderTaskManager::RequestKey PlaceholderTaskManager::GenerateRequestKeyLocked()
{
    PurgeExpiredCancellationRecordsLocked();
    do {
        if (nextReqKeyValue_ == INVALID_REQUEST_VALUE) {
            nextReqKeyValue_ = INITIAL_REQUEST_VALUE;
        }
        uint64_t requestValue = nextReqKeyValue_;
        nextReqKeyValue_ =
            requestValue == std::numeric_limits<uint64_t>::max() ? INITIAL_REQUEST_VALUE : requestValue + 1;
        RequestKey reqKey(REQUEST_KEY_SIZE);
        for (size_t index = 0; index < reqKey.size(); ++index) {
            reqKey[index] = static_cast<uint8_t>(requestValue >> (index * BITS_PER_BYTE));
        }
        if (taskMap_.find(reqKey) == taskMap_.end() &&
            cancellationRecordMap_.find(reqKey) == cancellationRecordMap_.end()) {
            return reqKey;
        }
    } while (nextReqKeyValue_ != INITIAL_REQUEST_VALUE);
    return {};
}

int32_t PlaceholderTaskManager::PrepareHydrateTaskLocked(const std::string &syncFolder,
                                                         const std::string &filePath,
                                                         uint32_t syncFolderIndex,
                                                         RequestKey &reqKey)
{
    if (stopping_) {
        LOGW("Reject hydrate task while scheduler is stopping");
        return E_TRY_AGAIN;
    }
    if (unregisteringFolders_.find(syncFolderIndex) != unregisteringFolders_.end()) {
        LOGW("Reject hydrate task for unregistering sync folder");
        return E_TRY_AGAIN;
    }
    auto taskKey = MakeTaskKey(syncFolder, filePath, syncFolderIndex);
    auto indexItem = taskKeyIndex_.find(taskKey);
    if (indexItem != taskKeyIndex_.end()) {
        auto taskItem = taskMap_.find(indexItem->second);
        if (taskItem != taskMap_.end() &&
            (taskItem->second->state == PlaceholderTaskState::PENDING ||
             taskItem->second->state == PlaceholderTaskState::IN_PROGRESS ||
             taskItem->second->cleanupPending.load())) {
            LOGW("Reject duplicate active hydrate task");
            return E_HYDRATE_IN_PROGRESS;
        }
        taskKeyIndex_.erase(indexItem);
    }

    if (nextCreateSeq_ == std::numeric_limits<uint64_t>::max()) {
        if (!taskMap_.empty()) {
            LOGE("Hydration queue sequence exhausted");
            return E_TRY_AGAIN;
        }
        nextCreateSeq_ = INITIAL_REQUEST_VALUE;
    }
    reqKey = GenerateRequestKeyLocked();
    if (reqKey.empty()) {
        LOGE("Hydration request key space exhausted");
        return E_TRY_AGAIN;
    }
    return E_OK;
}

int32_t PlaceholderTaskManager::CreateHydrateTask(const std::string &syncFolder,
                                                  const std::string &filePath,
                                                  const std::string &bundleName,
                                                  uint32_t syncFolderIndex,
                                                  CloudDiskHydratePriority priority,
                                                  UniqueFd validationFd,
                                                  RequestKey &reqKey,
                                                  const PlaceholderProgressContext &progressContext)
{
    reqKey.clear();
    if (syncFolder.empty() || filePath.empty() || bundleName.empty() || validationFd < 0 ||
        !IsValidPriority(priority)) {
        LOGE("Invalid hydrate task context");
        return E_INVALID_ARG;
    }
    struct stat metadata {};
    if (fstat(validationFd, &metadata) != 0 || metadata.st_size < 0) {
        LOGE("Read hydration metadata failed, errno:%{public}d", errno);
        return E_TRY_AGAIN;
    }

    bool shouldSchedule = false;
    {
        std::lock_guard<std::mutex> lock(mapMutex_);
        int32_t ret = PrepareHydrateTaskLocked(syncFolder, filePath, syncFolderIndex, reqKey);
        if (ret != E_OK) {
            LOGW("Prepare hydrate task failed, ret:%{public}d", ret);
            return ret;
        }
        auto task = std::make_shared<PlaceholderTaskRecord>();
        if (task == nullptr) {
            return E_TRY_AGAIN;
        }
        task->reqKey = reqKey;
        task->syncFolder = syncFolder;
        task->filePath = filePath;
        task->bundleName = bundleName;
        task->syncFolderIndex = syncFolderIndex;
        task->priority = priority;
        SetHydrateProgressContext(*task, progressContext);
        task->deviceId = static_cast<uint64_t>(metadata.st_dev);
        task->inodeId = static_cast<uint64_t>(metadata.st_ino);
        task->totalSize = static_cast<uint64_t>(metadata.st_size);
        task->logicalSize = static_cast<uint64_t>(metadata.st_size);
        task->createSeq = nextCreateSeq_++;
        taskMap_[reqKey] = task;
        taskKeyIndex_[MakeTaskKey(syncFolder, filePath, syncFolderIndex)] = reqKey;
        shouldSchedule = GetActiveCountLocked(bundleName, task->userId) < CLOUD_DISK_MAX_ACTIVE_TASKS_PER_APP;
        NotifyProgressLocked(task);
    }
    if (shouldSchedule) {
        ScheduleDispatch();
    }
    return E_OK;
}

bool PlaceholderTaskManager::HasOutstandingTask(const std::string &syncFolder,
                                                const std::string &filePath,
                                                uint32_t syncFolderIndex)
{
    std::lock_guard<std::mutex> lock(mapMutex_);
    auto taskKey = MakeTaskKey(syncFolder, filePath, syncFolderIndex);
    auto indexItem = taskKeyIndex_.find(taskKey);
    if (indexItem == taskKeyIndex_.end()) {
        return false;
    }
    auto taskItem = taskMap_.find(indexItem->second);
    if (taskItem == taskMap_.end()) {
        taskKeyIndex_.erase(indexItem);
        return false;
    }
    // A terminal task remains outstanding while EraseTaskLocked tears down its fds and temp file.
    auto state = taskItem->second->state.load();
    if (state != PlaceholderTaskState::PENDING && state != PlaceholderTaskState::IN_PROGRESS &&
        !taskItem->second->cleanupPending.load()) {
        taskKeyIndex_.erase(indexItem);
        return false;
    }
    return true;
}

int32_t PlaceholderTaskManager::CancelTask(const std::string &syncFolder,
                                           const std::string &filePath,
                                           uint32_t syncFolderIndex,
                                           const HydrateProgressOwner &cancelOwner)
{
    std::shared_ptr<PlaceholderTaskRecord> task;
    {
        std::lock_guard<std::mutex> lock(mapMutex_);
        auto taskKey = MakeTaskKey(syncFolder, filePath, syncFolderIndex);
        auto indexItem = taskKeyIndex_.find(taskKey);
        if (indexItem != taskKeyIndex_.end()) {
            auto taskItem = taskMap_.find(indexItem->second);
            if (taskItem != taskMap_.end()) {
                task = taskItem->second;
            } else {
                taskKeyIndex_.erase(indexItem);
            }
        }
    }
    bool cancelled = false;
    if (task != nullptr) {
        std::lock_guard<std::mutex> lock(task->mutex);
        if (task->state == PlaceholderTaskState::PENDING || task->state == PlaceholderTaskState::IN_PROGRESS) {
            CancelTaskRecordLocked(task, PlaceholderTaskCancelReason::USER_REQUEST, cancelOwner);
            cancelled = true;
        }
    }
    ScheduleDispatch();
    if (!cancelled) {
        LOGW("Cancel hydrate task failed: no outstanding task");
    }
    return cancelled ? E_OK : E_NO_HYDRATION_IN_PROGRESS;
}

void PlaceholderTaskManager::CancelTasksBySyncFolder(const std::string &bundleName,
                                                     uint32_t syncFolderIndex,
                                                     PlaceholderTaskCancelReason reason)
{
    std::vector<std::shared_ptr<PlaceholderTaskRecord>> tasks;
    {
        std::lock_guard<std::mutex> lock(mapMutex_);
        for (const auto &[_, task] : taskMap_) {
            if (task->bundleName == bundleName && task->syncFolderIndex == syncFolderIndex) {
                tasks.push_back(task);
            }
        }
    }
    for (const auto &task : tasks) {
        std::lock_guard<std::mutex> lock(task->mutex);
        if (task->state == PlaceholderTaskState::PENDING || task->state == PlaceholderTaskState::IN_PROGRESS) {
            CancelTaskRecordLocked(task, reason);
        }
    }
    ScheduleDispatch();
}

void PlaceholderTaskManager::BeginUnregisterSyncFolder(uint32_t syncFolderIndex)
{
    std::vector<std::shared_ptr<PlaceholderTaskRecord>> tasks;
    {
        std::lock_guard<std::mutex> lock(mapMutex_);
        // Insert the marker and snapshot tasks under the same lock: a task created after this
        // point is rejected by PrepareHydrateTaskLocked instead of racing the cleanup.
        unregisteringFolders_.insert(syncFolderIndex);
        for (const auto &[_, task] : taskMap_) {
            if (task->syncFolderIndex == syncFolderIndex) {
                tasks.push_back(task);
            }
        }
    }
    for (const auto &task : tasks) {
        // Wait for an in-flight Execute to leave the task mutex, then erase the task and its
        // temp file before the caller starts walking the filesystem.
        std::lock_guard<std::mutex> lock(task->mutex);
        if (task->state == PlaceholderTaskState::PENDING || task->state == PlaceholderTaskState::IN_PROGRESS) {
            CancelTaskRecordLocked(task, PlaceholderTaskCancelReason::UNREGISTER);
        }
    }
    ScheduleDispatch();
}

void PlaceholderTaskManager::EndUnregisterSyncFolder(uint32_t syncFolderIndex)
{
    std::lock_guard<std::mutex> lock(mapMutex_);
    unregisteringFolders_.erase(syncFolderIndex);
}

void PlaceholderTaskManager::CancelAllTasks(PlaceholderTaskCancelReason reason)
{
    std::vector<std::shared_ptr<PlaceholderTaskRecord>> tasks;
    {
        std::lock_guard<std::mutex> lock(mapMutex_);
        LogQueueSummaryLocked("CancelAllTasks");
        for (const auto &[_, task] : taskMap_) {
            tasks.push_back(task);
        }
    }
    for (const auto &task : tasks) {
        std::lock_guard<std::mutex> lock(task->mutex);
        CancelTaskRecordLocked(task, reason);
    }
    ScheduleDispatch();
    deadlineCv_.notify_all();
}

void PlaceholderTaskManager::ClearCancellationRecords()
{
    std::lock_guard<std::mutex> lock(mapMutex_);
    cancellationRecordMap_.clear();
    cancellationOrder_.clear();
}

std::shared_ptr<PlaceholderTaskRecord> PlaceholderTaskManager::FindTask(const RequestKey &reqKey)
{
    std::lock_guard<std::mutex> lock(mapMutex_);
    auto task = taskMap_.find(reqKey);
    return task == taskMap_.end() ? nullptr : task->second;
}

bool PlaceholderTaskManager::GetTaskState(const RequestKey &reqKey, PlaceholderTaskState &state)
{
    std::lock_guard<std::mutex> lock(mapMutex_);
    auto task = taskMap_.find(reqKey);
    if (task == taskMap_.end()) {
        return false;
    }
    state = task->second->state.load();
    return true;
}

void PlaceholderTaskManager::CleanOrphanHydrationTempFiles(int32_t userId)
{
    if (userId < 0) {
        LOGW("Skip orphan hydration temp cleanup for invalid user");
        return;
    }
    std::string tempDir = GetHydrationTempDir(userId);
    DIR *dir = opendir(tempDir.c_str());
    if (dir == nullptr) {
        int32_t error = errno;
        if (error != ENOENT) {
            LOGW("Open hydration temp dir for cleanup failed, dir:%{private}s, errno:%{public}d", tempDir.c_str(),
                 error);
        }
        return;
    }
    uint32_t cleanedCount = 0;
    struct dirent *entry = nullptr;
    for (errno = 0; (entry = readdir(dir)) != nullptr; errno = 0) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        std::string tempPath = tempDir + "/" + entry->d_name;
        if (unlink(tempPath.c_str()) < 0 && errno != ENOENT) {
            LOGW("Remove orphan hydration temp file failed, path:%{private}s, errno:%{public}d", tempPath.c_str(),
                 errno);
            continue;
        }
        ++cleanedCount;
    }
    if (errno != 0) {
        LOGW("Read hydration temp dir for cleanup failed, dir:%{private}s, errno:%{public}d", tempDir.c_str(), errno);
    }
    if (closedir(dir) < 0) {
        LOGW("Close hydration temp dir failed, errno:%{public}d", errno);
    }
    if (cleanedCount > 0) {
        LOGI("Cleaned orphan hydration temp files, count:%{public}u, dir:%{private}s", cleanedCount, tempDir.c_str());
    }
}

std::shared_ptr<PlaceholderTaskRecord> PlaceholderTaskManager::SelectNextTaskLocked()
{
    std::shared_ptr<PlaceholderTaskRecord> selected;
    for (const auto &[_, task] : taskMap_) {
        if (task->state != PlaceholderTaskState::PENDING ||
            GetActiveCountLocked(task->bundleName, task->userId) >= CLOUD_DISK_MAX_ACTIVE_TASKS_PER_APP) {
            continue;
        }
        if (selected == nullptr || task->priority > selected->priority ||
            (task->priority == selected->priority && task->createSeq < selected->createSeq)) {
            selected = task;
        }
    }
    return selected;
}

void PlaceholderTaskManager::ScheduleDispatch()
{
    std::lock_guard<std::mutex> lock(mapMutex_);
    if (!running_ || stopping_ || dispatchScheduled_) {
        return;
    }
    dispatchScheduled_ = true;
    dispatchQueue_.submit([this] { DispatchLoop(); });
}

void PlaceholderTaskManager::DispatchLoop()
{
    bool dispatching = true;
    while (dispatching) {
        std::shared_ptr<PlaceholderTaskRecord> task;
        {
            std::lock_guard<std::mutex> lock(mapMutex_);
            if (!running_ || stopping_) {
                dispatchScheduled_ = false;
                dispatching = false;
                continue;
            }
            task = SelectNextTaskLocked();
            if (task == nullptr) {
                dispatchScheduled_ = false;
                dispatching = false;
                continue;
            }
        }
        ActivateAndDispatch(task);
    }
}

int32_t PlaceholderTaskManager::PrepareHydrationResourcesLocked(const std::shared_ptr<PlaceholderTaskRecord> &task,
                                                                UniqueFd &outputFd,
                                                                HydrationFileMetadata &metadata)
{
    int32_t ret = OpenValidatedHydrationFile(task->mountSyncFolder, task->hmdfsPath, outputFd, metadata);
    if (ret != E_OK) {
        LOGW("Cancel pending hydration because activation validation failed, ret:%{public}d", ret);
        CancelTaskRecordLocked(task, PlaceholderTaskCancelReason::INTERNAL_ERROR);
        return ret;
    }
    if (metadata.deviceId != task->deviceId || metadata.inodeId != task->inodeId) {
        LOGW("Cancel pending hydration because file identity changed");
        CancelTaskRecordLocked(task, PlaceholderTaskCancelReason::INTERNAL_ERROR);
        return E_INVALID_ARG;
    }
    if (task->userId < 0) {
        LOGW("Cancel pending hydration because user identity is invalid");
        CancelTaskRecordLocked(task, PlaceholderTaskCancelReason::INTERNAL_ERROR);
        return E_INVALID_ARG;
    }
    // The file flips to PARTIALLY_HYDRATED at activation: hydration is committed to and
    // observers see the in-progress state from task start. setxattr never moves
    // atime/mtime, so the state change needs no timestamp restore. A later temp file
    // creation failure intentionally leaves the PARTIALLY state behind; the next read
    // simply re-hydrates.
    task->outputFd = std::move(outputFd);
    ret = EnsurePartialStateLocked(task);
    if (ret != E_OK) {
        LOGW("Cancel pending hydration because partial state transition failed, ret:%{public}d", ret);
        CancelTaskRecordLocked(task, PlaceholderTaskCancelReason::INTERNAL_ERROR);
        return ret;
    }
    // Hydration data first lands in a service-private temp file so the target file stays
    // completely untouched while chunks arrive. The temp is attached to the task before
    // dispatch so every later failure path unlinks it through EraseTaskLocked.
    std::string tempPath;
    UniqueFd tempFd;
    ret = OpenHydrationTempFile(task->userId, task->deviceId, task->inodeId, tempFd, tempPath);
    if (ret != E_OK) {
        LOGW("Cancel pending hydration because temp file creation failed, ret:%{public}d", ret);
        CancelTaskRecordLocked(task, PlaceholderTaskCancelReason::INTERNAL_ERROR);
        return ret;
    }
    task->tempFd = std::move(tempFd);
    task->tempPath = std::move(tempPath);
    task->tempSize = 0;
    return E_OK;
}

void PlaceholderTaskManager::ActivateAndDispatch(const std::shared_ptr<PlaceholderTaskRecord> &task)
{
    std::lock_guard<std::mutex> fileLock(GetPlaceholderFileMutex(task->hmdfsPath));
    std::lock_guard<std::mutex> lock(task->mutex);
    if (task->state != PlaceholderTaskState::PENDING) {
        return;
    }

    UniqueFd outputFd;
    HydrationFileMetadata metadata;
    int32_t ret = PrepareHydrationResourcesLocked(task, outputFd, metadata);
    if (ret != E_OK) {
        CLOUD_DISK_FAULT_REPORT({task->bundleName, CloudFile::FaultOperation::START_HYDRATION,
            CloudFile::FaultType::FILE, ret, "thirdDiskPlaceholderFault|stage=prepare"});
        return;
    }

    CloudDiskCallbackReqHead reqHead{};
    reqHead.syncFolderPath = {task->syncFolder.data(), task->syncFolder.length()};
    reqHead.reqKey = {task->reqKey.data(), task->reqKey.size()};
    CloudDiskPathInfo pathInfo{task->filePath.data(), task->filePath.length()};
    ret = PlaceholderCallbackManager::GetInstance().DispatchFetchData(task->bundleName, task->syncFolderIndex, reqHead,
                                                                      pathInfo, task->priority);
    if (ret != E_OK) {
        CLOUD_DISK_FAULT_REPORT({task->bundleName, CloudFile::FaultOperation::START_HYDRATION,
            CloudFile::FaultType::FILE, ret, "Dispatch fetch data failed"});
        CancelTaskRecordLocked(task, PlaceholderTaskCancelReason::DISPATCH_FAILED);
        return;
    }
    task->totalSize = metadata.logicalSize;
    task->logicalSize = metadata.logicalSize;
    // Snapshot timestamps at activation so the copy-back can restore them; the copy is
    // the only operation that moves the target's timestamps, with the task-end restore
    // in EraseTaskLocked as a catch-all. Hydration itself must not change atime/mtime.
    task->savedAtime = metadata.savedAtime;
    task->savedMtime = metadata.savedMtime;
    task->timestampsSaved = true;
    task->fetchDispatched = true;
    task->state = PlaceholderTaskState::IN_PROGRESS;
    MarkTaskActiveLocked(task);
    NotifyProgressLocked(task);
}

void PlaceholderTaskManager::DeadlineLoop()
{
    bool monitoring = true;
    while (monitoring) {
        std::vector<RequestKey> expiredKeys;
        {
            std::unique_lock<std::mutex> lock(mapMutex_);
            deadlineCv_.wait(lock, [this] { return !running_ || !deadlineMap_.empty(); });
            if (!running_) {
                monitoring = false;
                continue;
            }
            auto earliest =
                std::min_element(deadlineMap_.begin(), deadlineMap_.end(),
                                 [](const auto &left, const auto &right) { return left.second < right.second; });
            auto now = std::chrono::steady_clock::now();
            if (earliest != deadlineMap_.end() && earliest->second > now) {
                deadlineCv_.wait_until(lock, earliest->second);
                continue;
            }
            for (const auto &[reqKey, deadline] : deadlineMap_) {
                if (deadline <= now) {
                    expiredKeys.push_back(reqKey);
                }
            }
        }
        for (const auto &reqKey : expiredKeys) {
            auto task = FindTask(reqKey);
            if (task == nullptr) {
                continue;
            }
            std::lock_guard<std::mutex> taskLock(task->mutex);
            bool expired = false;
            {
                std::lock_guard<std::mutex> lock(mapMutex_);
                auto deadline = deadlineMap_.find(reqKey);
                expired = deadline != deadlineMap_.end() && deadline->second <= std::chrono::steady_clock::now();
            }
            if (expired) {
                LOGW("Hydration task idle timeout reached");
                CancelTaskRecordLocked(task, PlaceholderTaskCancelReason::TIMEOUT);
            }
        }
        ScheduleDispatch();
    }
}

void PlaceholderTaskManager::RefreshDeadlineLocked(const std::shared_ptr<PlaceholderTaskRecord> &task)
{
    std::lock_guard<std::mutex> lock(mapMutex_);
    auto item = taskMap_.find(task->reqKey);
    if (item != taskMap_.end() && item->second == task) {
        deadlineMap_[task->reqKey] = std::chrono::steady_clock::now() + HYDRATION_IDLE_TIMEOUT;
        deadlineCv_.notify_one();
    }
}

int32_t PlaceholderTaskManager::EnsurePartialStateLocked(const std::shared_ptr<PlaceholderTaskRecord> &task)
{
    uint8_t placeholderState = PLACEHOLDER_STATE_NONE;
    int32_t ret = GetFilePlaceholderState(task->outputFd, placeholderState);
    if (ret != E_OK) {
        LOGE("Read hydration state failed, ret:%{public}d, state:%{public}u", ret, placeholderState);
        return ConvertHydrationStateError(ret);
    }
    if (!IsValidPlaceholderState(placeholderState)) {
        LOGE("Invalid hydration state, state:%{public}u", placeholderState);
        return E_INVALID_PLACEHOLDER_STATE;
    }
    if (placeholderState != PLACEHOLDER_STATE_UNHYDRATED && placeholderState != PLACEHOLDER_STATE_PARTIALLY_HYDRATED) {
        LOGE("Unexpected hydration state, state:%{public}u", placeholderState);
        return E_TRY_AGAIN;
    }
    if (placeholderState == PLACEHOLDER_STATE_UNHYDRATED) {
        uint8_t oldState = PLACEHOLDER_STATE_NONE;
        ret = SetFilePlaceholderState(task->outputFd, PLACEHOLDER_STATE_PARTIALLY_HYDRATED, oldState);
        if (ret != E_OK) {
            LOGE("Set partial hydration state failed, ret:%{public}d", ret);
            return ConvertHydrationIoError(ret);
        }
        if (!IsValidPlaceholderState(oldState)) {
            LOGE("Invalid old hydration state, state:%{public}u", oldState);
            return E_INVALID_PLACEHOLDER_STATE;
        }
        if (oldState != PLACEHOLDER_STATE_UNHYDRATED && oldState != PLACEHOLDER_STATE_PARTIALLY_HYDRATED) {
            LOGE("Unexpected old hydration state, state:%{public}u", oldState);
            return E_TRY_AGAIN;
        }
    }
    return E_OK;
}

int32_t PlaceholderTaskManager::SetCompleteStateLocked(const std::shared_ptr<PlaceholderTaskRecord> &task)
{
    uint8_t placeholderState = PLACEHOLDER_STATE_NONE;
    int32_t ret = GetFilePlaceholderState(task->outputFd, placeholderState);
    if (ret != E_OK) {
        LOGE("Read hydration state before completion failed, ret:%{public}d", ret);
        return ConvertHydrationStateError(ret);
    }
    if (!IsValidPlaceholderState(placeholderState)) {
        LOGE("Invalid hydration state before completion, state:%{public}u", placeholderState);
        return E_INVALID_PLACEHOLDER_STATE;
    }
    if (placeholderState != PLACEHOLDER_STATE_UNHYDRATED && placeholderState != PLACEHOLDER_STATE_PARTIALLY_HYDRATED) {
        LOGE("Unexpected hydration state before completion, state:%{public}u", placeholderState);
        return E_TRY_AGAIN;
    }
    uint8_t oldState = PLACEHOLDER_STATE_NONE;
    ret = SetFilePlaceholderState(task->outputFd, PLACEHOLDER_STATE_FULLY_HYDRATED, oldState);
    if (ret != E_OK) {
        LOGE("Set complete hydration state failed, ret:%{public}d", ret);
        return ConvertHydrationIoError(ret);
    }
    if (!IsValidPlaceholderState(oldState)) {
        LOGE("Invalid old hydration state before completion, state:%{public}u", oldState);
        return E_INVALID_PLACEHOLDER_STATE;
    }
    if (oldState != PLACEHOLDER_STATE_UNHYDRATED && oldState != PLACEHOLDER_STATE_PARTIALLY_HYDRATED) {
        LOGE("Unexpected old hydration state before completion, state:%{public}u", oldState);
        return E_TRY_AGAIN;
    }
    return E_OK;
}

int32_t PlaceholderTaskManager::Execute(const std::string &callerBundleName,
                                        uint32_t syncFolderIndex,
                                        const CallbackExecuteRequest &request)
{
    if (request.reqKey.empty() || request.reqKey.size() > MAX_CALLBACK_REQUEST_KEY_SIZE ||
        (request.callbackType != static_cast<int32_t>(CloudDiskCallbackType::FETCH_DATA) &&
         request.callbackType != static_cast<int32_t>(CloudDiskCallbackType::CANCEL_FETCH_DATA))) {
        LOGE("Invalid Execute request");
        return E_INVALID_ARG;
    }
    auto task = FindTask(request.reqKey);
    if (task == nullptr) {
        std::lock_guard<std::mutex> lock(mapMutex_);
        return FindCancellationResultLocked(callerBundleName, syncFolderIndex, request);
    }
    if (task->bundleName != callerBundleName || task->syncFolderIndex != syncFolderIndex) {
        LOGE("Execute provider does not match task");
        return E_CALLBACK_NOT_REGISTERED;
    }
    if (task->syncFolder != request.syncFolder || task->filePath != request.filePath) {
        LOGE("Execute path does not match task");
        return E_INVALID_ARG;
    }
    std::lock_guard<std::mutex> lock(task->mutex);
    switch (task->state.load()) {
        case PlaceholderTaskState::CANCELLED:
            LOGW("Execute hydrate request rejected: task cancelled");
            return E_CANCELLED;
        case PlaceholderTaskState::COMPLETED:
            return E_NO_HYDRATION_IN_PROGRESS;
        case PlaceholderTaskState::PENDING:
            LOGW("Execute hydrate request rejected: task still pending");
            return E_TRY_AGAIN;
        default:
            break;
    }
    if (request.callbackType == static_cast<int32_t>(CloudDiskCallbackType::CANCEL_FETCH_DATA)) {
        CancelTaskRecordLocked(task, PlaceholderTaskCancelReason::USER_REQUEST);
        ScheduleDispatch();
        return E_OK;
    }
    int32_t ret = ExecuteFetchDataLocked(task, request);
    if (ret != E_OK) {
        CLOUD_DISK_FAULT_REPORT({task->bundleName, CloudFile::FaultOperation::START_HYDRATION,
            CloudFile::FaultType::FILE, ret, "thirdDiskPlaceholderFault|stage=fetchData"});
    }
    return ret;
}

int32_t PlaceholderTaskManager::ExecuteFetchDataLocked(const std::shared_ptr<PlaceholderTaskRecord> &task,
                                                       const CallbackExecuteRequest &request)
{
    if (IsInvalidFetchDataRequest(task, request)) {
        LOGE("Invalid Execute data bounds");
        return E_INVALID_ARG;
    }
    if (task->outputFd < 0) {
        LOGE("Invalid Execute task fd");
        CancelTaskRecordLocked(task, PlaceholderTaskCancelReason::INTERNAL_ERROR);
        ScheduleDispatch();
        return E_TRY_AGAIN;
    }
    // The task fd pins a deleted inode invisibly: hydrating it would write a ghost
    // file and double-decrement the ancestor count. Probe the target on every chunk
    // so the provider learns about a deleted file immediately instead of after the
    // full transfer; any failed probe ends the task with the mapped errno.
    if (!task->hmdfsPath.empty() && access(task->hmdfsPath.c_str(), F_OK) != 0) {
        int32_t error = errno;
        LOGW("Access target failed, path:%{private}s, errno:%{public}d", task->hmdfsPath.c_str(), error);
        CancelTaskRecordLocked(task, PlaceholderTaskCancelReason::INTERNAL_ERROR);
        ScheduleDispatch();
        return ConvertHydrationIoError(error);
    }
    if (task->tempFd < 0) {
        LOGE("Invalid Execute task temp fd");
        CancelTaskRecordLocked(task, PlaceholderTaskCancelReason::INTERNAL_ERROR);
        ScheduleDispatch();
        return E_TRY_AGAIN;
    }
    task->totalSize = request.totalSize;
    task->totalSizeInitialized = true;
    int32_t ret = WriteHydrationData(task->tempFd, request);
    if (ret != E_OK) {
        return ret;
    }
    // A written chunk is trustworthy progress; a failed write is not recorded (A-05 contract).
    RecordHydrationRange(task, request.offset, request.size);
    task->tempSize = std::max(task->tempSize, request.offset + request.size);
    ret = CommitFetchDataLocked(task, request);
    if (ret != E_OK) {
        return ret;
    }

    uint64_t remainingSize = task->cachedSize < task->totalSize ? task->totalSize - task->cachedSize : 0;
    task->cachedSize += std::min(request.size, remainingSize);
    if (request.isComplete) {
        // Keep the task outstanding until EraseTaskLocked has released the fds and unlinked the
        // temp file; the file state is already 3 at this point.
        task->cleanupPending = true;
        task->state = PlaceholderTaskState::COMPLETED;
        NotifyProgressLocked(task);
        EraseTaskLocked(task);
        ScheduleDispatch();
    } else {
        RefreshDeadlineLocked(task);
        NotifyProgressLocked(task);
    }
    return E_OK;
}

static void RepairHydrationMetadata(const std::shared_ptr<PlaceholderTaskRecord> &task)
{
    if (task->mountSyncFolder.empty()) {
        return;
    }
    // The file transitions from counted (1/2) to uncounted (3): decrease the count.
    int32_t countRet = RefreshAncestorPlaceholderCount(task->mountSyncFolder, task->hmdfsPath, -1);
    int32_t dentryRet = E_OK;
    if (task->userId >= 0) {
        dentryRet = UpdateDentryPlaceholderState(task->userId, task->syncFolderIndex, task->hmdfsPath,
                                                 PLACEHOLDER_STATE_FULLY_HYDRATED);
    }
    if (countRet == E_OK && dentryRet == E_OK) {
        return;
    }
    // The data and the fully hydrated state are already published, so the task cannot stay
    // outstanding forever. Report the metadata drift and repair the subtree now; the retry-state
    // machine is tracked separately (D-04).
    LOGW("Hydration metadata update failed, countRet:%{public}d, dentryRet:%{public}d, path:%{private}s", countRet,
         dentryRet, task->hmdfsPath.c_str());
    if (task->userId < 0) {
        return;
    }
    int32_t recountRet =
        RecountPlaceholderState(task->mountSyncFolder, task->hmdfsPath, task->userId, task->syncFolderIndex);
    if (recountRet != E_OK) {
        LOGW("Hydration metadata recount failed, ret:%{public}d, path:%{private}s", recountRet,
             task->hmdfsPath.c_str());
    }
}

int32_t PlaceholderTaskManager::CommitFetchDataLocked(const std::shared_ptr<PlaceholderTaskRecord> &task,
                                                      const CallbackExecuteRequest &request)
{
    if (!request.isComplete) {
        return E_OK;
    }
    // Final delivery: this is the first moment the target file is written. All received
    // bytes are copied back from the service-private temp file in one shot; the copy
    // restores the snapshot timestamps on all of its exits, and a failure here leaves
    // the task retryable with the temp file intact.
    // The activation-time logical size is authoritative; the provider-reported totalSize is not.
    bool fullyWritten = task->logicalSize == 0 ||
                        (task->tempSize == task->logicalSize &&
                         IsHydrationCoverageComplete(task, task->logicalSize));
    int32_t ret = CopyHydrationTempToOutput(task);
    if (ret != E_OK) {
        LOGE("Copy hydration temp data to target failed, ret:%{public}d, path:%{private}s", ret,
             task->tempPath.c_str());
        return ret;
    }
    if (fsync(task->outputFd) < 0) {
        int32_t error = errno;
        LOGE("Flush completed hydration failed, errno:%{public}d", error);
        return ConvertHydrationIoError(error);
    }
    if (!fullyWritten) {
        // Keep the original Execute result and task lifecycle. Only the state promotion is
        // withheld, so the next read starts a new hydration instead of trusting missing data.
        LOGW("Hydration final delivery is incomplete, keep partial state, tempSize:%{public}" PRIu64
             ", logicalSize:%{public}" PRIu64 ", path:%{private}s",
             task->tempSize, task->logicalSize, task->hmdfsPath.c_str());
        return E_OK;
    }
    ret = SetCompleteStateLocked(task);
    if (ret != E_OK) {
        return ret;
    }
    RepairHydrationMetadata(task);
    return E_OK;
}

void PlaceholderTaskManager::CancelTaskRecordLocked(const std::shared_ptr<PlaceholderTaskRecord> &task,
                                                    PlaceholderTaskCancelReason reason,
                                                    const HydrateProgressOwner &cancelOwner)
{
    if (task->state != PlaceholderTaskState::PENDING && task->state != PlaceholderTaskState::IN_PROGRESS) {
        return;
    }
    bool notifyCallback = !task->cancelCallbackAttempted && ShouldNotifyCancellation(reason);
    // Cancellation also tears down fds and the temp file; keep the identity index outstanding
    // until EraseTaskLocked removes the record.
    task->cleanupPending = true;
    task->state = PlaceholderTaskState::CANCELLED;
    NotifyProgressLocked(task, cancelOwner);
    if (notifyCallback) {
        task->cancelCallbackAttempted = true;
    }
    if (ShouldKeepCancellationRecord(reason) && (task->fetchDispatched || task->cancelCallbackAttempted)) {
        AddCancellationRecordLocked(task);
    }
    if (notifyCallback) {
        CloudDiskCallbackReqHead reqHead{};
        reqHead.syncFolderPath = {task->syncFolder.data(), task->syncFolder.length()};
        reqHead.reqKey = {task->reqKey.data(), task->reqKey.size()};
        CloudDiskPathInfo pathInfo{task->filePath.data(), task->filePath.length()};
        int32_t dispatchRet = PlaceholderCallbackManager::GetInstance().DispatchCancelFetchData(
            task->bundleName, task->syncFolderIndex, reqHead, pathInfo);
        if (dispatchRet != E_OK) {
            LOGW("Dispatch hydration cancellation failed, ret:%{public}d", dispatchRet);
        }
    }
    if (reason == PlaceholderTaskCancelReason::USER_REQUEST && task->outputFd >= 0 && task->tempFd >= 0 &&
        task->tempSize > 0) {
        // A user cancellation keeps the bytes already received: copy them back so a later
        // retry resumes from the partially hydrated file. The copy restores the snapshot
        // timestamps itself; failure only warns and the task still ends cancelled below.
        int32_t copyRet = CopyHydrationTempToOutput(task);
        if (copyRet != E_OK) {
            LOGW("Copy partial hydration data on cancel failed, ret:%{public}d, path:%{private}s", copyRet,
                 task->tempPath.c_str());
        }
    }
    EraseTaskLocked(task);
}

void PlaceholderTaskManager::PurgeExpiredCancellationRecordsLocked()
{
    auto now = std::chrono::steady_clock::now();
    for (auto item = cancellationRecordMap_.begin(); item != cancellationRecordMap_.end();) {
        if (item->second.expiresAt <= now) {
            item = cancellationRecordMap_.erase(item);
        } else {
            ++item;
        }
    }
    cancellationOrder_.erase(std::remove_if(cancellationOrder_.begin(), cancellationOrder_.end(),
                                            [this](const auto &item) {
                                                auto cancellationRecord = cancellationRecordMap_.find(item.first);
                                                return cancellationRecord == cancellationRecordMap_.end() ||
                                                       cancellationRecord->second.createSeq != item.second;
                                            }),
                             cancellationOrder_.end());
}

void PlaceholderTaskManager::AddCancellationRecordLocked(const std::shared_ptr<PlaceholderTaskRecord> &task)
{
    std::lock_guard<std::mutex> lock(mapMutex_);
    PurgeExpiredCancellationRecordsLocked();
    if (nextCancellationSeq_ == std::numeric_limits<uint64_t>::max()) {
        nextCancellationSeq_ = INITIAL_REQUEST_VALUE;
    }
    CancelledTaskRecord cancellationRecord;
    cancellationRecord.reqKey = task->reqKey;
    cancellationRecord.syncFolder = task->syncFolder;
    cancellationRecord.filePath = task->filePath;
    cancellationRecord.bundleName = task->bundleName;
    cancellationRecord.syncFolderIndex = task->syncFolderIndex;
    cancellationRecord.expiresAt = std::chrono::steady_clock::now() + CANCELLATION_RECORD_TTL;
    cancellationRecord.createSeq = nextCancellationSeq_++;
    cancellationRecordMap_[task->reqKey] = cancellationRecord;
    cancellationOrder_.emplace_back(task->reqKey, cancellationRecord.createSeq);

    auto countForApp = [this, &task] {
        return static_cast<size_t>(
            std::count_if(cancellationRecordMap_.begin(), cancellationRecordMap_.end(),
                          [&task](const auto &item) { return item.second.bundleName == task->bundleName; }));
    };
    while (countForApp() > MAX_CANCELLATION_RECORDS_PER_APP) {
        auto oldest =
            std::find_if(cancellationOrder_.begin(), cancellationOrder_.end(), [this, &task](const auto &item) {
                auto cancellationRecord = cancellationRecordMap_.find(item.first);
                return cancellationRecord != cancellationRecordMap_.end() &&
                       cancellationRecord->second.createSeq == item.second &&
                       cancellationRecord->second.bundleName == task->bundleName;
            });
        if (oldest == cancellationOrder_.end()) {
            break;
        }
        cancellationRecordMap_.erase(oldest->first);
        cancellationOrder_.erase(oldest);
    }
    while (cancellationRecordMap_.size() > MAX_CANCELLATION_RECORDS_GLOBAL && !cancellationOrder_.empty()) {
        const auto oldest = cancellationOrder_.front();
        cancellationOrder_.pop_front();
        auto cancellationRecord = cancellationRecordMap_.find(oldest.first);
        if (cancellationRecord != cancellationRecordMap_.end() &&
            cancellationRecord->second.createSeq == oldest.second) {
            cancellationRecordMap_.erase(cancellationRecord);
        }
    }
}

int32_t PlaceholderTaskManager::FindCancellationResultLocked(const std::string &callerBundleName,
                                                             uint32_t syncFolderIndex,
                                                             const CallbackExecuteRequest &request)
{
    PurgeExpiredCancellationRecordsLocked();
    auto cancellationRecord = cancellationRecordMap_.find(request.reqKey);
    if (cancellationRecord == cancellationRecordMap_.end()) {
        LOGW("Execute hydrate request failed: task not found");
        return E_NO_HYDRATION_IN_PROGRESS;
    }
    if (cancellationRecord->second.bundleName != callerBundleName ||
        cancellationRecord->second.syncFolderIndex != syncFolderIndex) {
        return E_CALLBACK_NOT_REGISTERED;
    }
    if (cancellationRecord->second.syncFolder != request.syncFolder ||
        cancellationRecord->second.filePath != request.filePath) {
        return E_INVALID_ARG;
    }
    return E_CANCELLED;
}

void PlaceholderTaskManager::NotifyProgressLocked(const std::shared_ptr<PlaceholderTaskRecord> &task,
    const HydrateProgressOwner &recipient)
{
    if (task->terminalProgressSent) {
        return;
    }
    task->terminalProgressSent =
        task->state == PlaceholderTaskState::COMPLETED || task->state == PlaceholderTaskState::CANCELLED;
    // App-initiated hydration has no accessor progress subscriber; skip the progress path entirely.
    const auto &progressOwner = recipient.accessorId != 0 ? recipient : task->owner;
    if (progressOwner.accessorId == 0) {
        return;
    }
    HydrateProgress progress;
    progress.filePath = task->absolutePath;
    progress.state = static_cast<int32_t>(task->state.load());
    progress.processedSize = task->cachedSize;
    progress.totalSize = task->totalSize;
    PlaceholderProgressManager::GetInstance().OnTaskProgress(task->reqKey, task->userId, progress, progressOwner);
}

void PlaceholderTaskManager::EraseTaskLocked(const std::shared_ptr<PlaceholderTaskRecord> &task)
{
    // The task ends here: restore the snapshot timestamps once more right before the
    // hydration fd closes, as a catch-all for paths without a copy-back (the copy
    // restores on its own exits). PENDING tasks saved no snapshot, so this is a no-op.
    RestoreHydrationTimestamps(task);
    int32_t fd = task->outputFd.Release();
    if (fd >= 0 && close(fd) < 0) {
        LOGE("Close hydration fd failed, errno:%{public}d", errno);
    }
    int32_t tempFd = task->tempFd.Release();
    if (tempFd >= 0 && close(tempFd) < 0) {
        LOGW("Close hydration temp fd failed, errno:%{public}d", errno);
    }
    if (!task->tempPath.empty() && unlink(task->tempPath.c_str()) < 0 && errno != ENOENT) {
        LOGW("Remove hydration temp file failed, path:%{private}s, errno:%{public}d", task->tempPath.c_str(), errno);
    }
    std::lock_guard<std::mutex> lock(mapMutex_);
    auto item = taskMap_.find(task->reqKey);
    if (item != taskMap_.end() && item->second == task) {
        ReleaseActiveSlotLocked(*task);
        auto taskKey = MakeTaskKey(task->syncFolder, task->filePath, task->syncFolderIndex);
        auto indexItem = taskKeyIndex_.find(taskKey);
        if (indexItem != taskKeyIndex_.end() && indexItem->second == task->reqKey) {
            taskKeyIndex_.erase(indexItem);
        }
        taskMap_.erase(item);
    }
    deadlineMap_.erase(task->reqKey);
    deadlineCv_.notify_one();
}

} // namespace OHOS::FileManagement::CloudDiskService
