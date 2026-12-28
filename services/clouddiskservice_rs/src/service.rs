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

//! Business entry points corresponding to ipc/src/cloud_disk_service.cpp.
//!
//! Sync-folder registration, change callbacks/history and file sync states use
//! the Rust implementation, as do placeholder file operations.

use std::collections::HashSet;
use std::fs;
use std::path::Path;
use std::sync::atomic::{AtomicBool, AtomicI32, Ordering};
use std::sync::{Arc, Mutex, OnceLock};
use std::time::Duration;

use cxx::UniquePtr;
use ipc::remote::RemoteObj;
use samgr::manage::SystemAbilityManager;
use system_ability_fwk::ability::Handler;

use crate::account_status_listener::AccountStatusListener;
use crate::common::error_codes::{
    error_reason, E_CALLBACK_NOT_REGISTERED, E_INVALID_ARG, E_INVALID_PLACEHOLDER_STATE,
    E_IPC_FAILED, E_LISTENER_ALREADY_REGISTERED, E_LISTENER_NOT_REGISTERED, E_OK,
    E_PERMISSION_DENIED, E_PERMISSION_SYSTEM, E_SYNC_FOLDER_NOT_REGISTERED,
    E_SYNC_FOLDER_PATH_UNAUTHORIZED, E_TRY_AGAIN,
};
use crate::common::types::{
    CallbackExecuteRequest, ChangesResult, FailedList, FileSyncState, PlaceholderCustomInfo,
    PlaceholderInfo, ResultList,
};
use crate::ffi::callback_remote::CallbackRemote;
use crate::ffi::{self, ffrt, utils};
use crate::framework::{AbilityHandler, ICloudDiskService, CLOUD_DISK_SERVICE_SA_ID};
use crate::monitor::DiskMonitor;
use crate::placeholder::{
    file as placeholder_file, system_accessor, HydrateProgressOwner, PlaceholderCallbackManager,
    PlaceholderProgressManager, PlaceholderTaskManager,
};
use crate::sync_folder_manager::{self, CloudDiskSyncFolder, SyncFolderValue};
use crate::sync_folder_service::{
    file_state, CloudDiskServiceCallbackManager, CloudDiskServiceSyncFolder,
};

const UNLOAD_DELAY_MS: u64 = 5_000;
const USER_UNLOCKED_REASON: &str = "usual.event.USER_UNLOCKED";
const GET_SYNC_FOLDERS_RETRY_ERR_CODE: i32 = 34_400_001;
const GET_SYNC_FOLDERS_MAX_RETRY_TIMES: u32 = 2;
const GET_SYNC_FOLDERS_RETRY_INTERVAL: Duration = Duration::from_millis(200);
const GET_SYNC_FOLDER_CHANGE_MAX: u64 = 100;
const GET_FILE_SYNC_MAX: usize = 100;
const SYNC_CONFLICTED: u8 = 5;

struct InitState {
    result: AtomicI32,
    stopped: AtomicBool,
}

// C++ startMutex_ protects initTask_ and initState_ together.
struct InitTask {
    handle: UniquePtr<ffrt::FfrtTaskHandle>,
    state: Option<Arc<InitState>>,
}

impl Default for InitTask {
    fn default() -> Self {
        Self {
            handle: UniquePtr::null(),
            state: None,
        }
    }
}

// SAFWK and the published stub share the same lifecycle state.
#[derive(Clone)]
pub(crate) struct CloudDiskService {
    init_task: Arc<Mutex<InitTask>>,
    ability_handler: Arc<Mutex<Option<AbilityHandler>>>,
    account_status_listener: Arc<AccountStatusListener>,
    // Corresponds to C++ unloadMutex_ and unloadTaskHandle_.
    unload_task_handle: Arc<Mutex<UniquePtr<ffrt::FfrtTaskHandle>>>,
}

impl CloudDiskService {
    pub(crate) fn get_instance() -> &'static Self {
        static INSTANCE: OnceLock<CloudDiskService> = OnceLock::new();
        INSTANCE.get_or_init(|| Self {
            init_task: Arc::new(Mutex::new(InitTask::default())),
            ability_handler: Arc::new(Mutex::new(None)),
            account_status_listener: Arc::new(AccountStatusListener::new()),
            unload_task_handle: Arc::new(Mutex::new(UniquePtr::null())),
        })
    }

    pub(crate) fn start(&self, handler: Handler, reason_name: String, reason_value: String) {
        info!("[OnStart] begin, reason={}, value={}", @public(&reason_name), @private(&reason_value));
        let mut init_task = self.init_task.lock().unwrap_or_else(|err| err.into_inner());
        if !init_task.handle.is_null() {
            warn!("[OnStart] service already started");
            return;
        }
        let state = Arc::new(InitState {
            result: AtomicI32::new(E_TRY_AGAIN),
            stopped: AtomicBool::new(false),
        });
        init_task.state = Some(Arc::clone(&state));
        if !handler.publish(self.clone()) {
            error!("[OnStart] publish failed");
            return;
        }
        *self
            .ability_handler
            .lock()
            .unwrap_or_else(|err| err.into_inner()) = Some(AbilityHandler::new(handler));

        let service = self.clone();
        let task_state = Arc::clone(&state);
        init_task.handle = ffrt::submit_task_with_handle(move || {
            let ret = service.init(&reason_name, &reason_value);
            task_state.result.store(ret, Ordering::Release);
        });
        let on_initialized = move || {
            let ret = state.result.load(Ordering::Acquire);
            if ret != E_OK && !state.stopped.load(Ordering::Acquire) {
                error!("[OnStart] initialization failed, ret={}", @public(ret));
                let ret = SystemAbilityManager::unload_system_ability(CLOUD_DISK_SERVICE_SA_ID);
                info!("[OnStart] unload after initialization failure, ret={}", @public(ret));
            }
        };
        if let Some(handle) = init_task.handle.as_ref() {
            // Keep unload outside the init task: OnStop waits for that task.
            ffrt::submit_task_after(handle, on_initialized);
            info!("[OnStart] published, initialization submitted");
        } else {
            error!("[OnStart] submit initialization failed");
            let _ = ffrt::spawn(on_initialized);
        }
    }

    fn init(&self, reason_name: &str, reason_value: &str) -> i32 {
        let Some(user_id) = get_user_id_by_start_reason(reason_name, reason_value) else {
            return E_TRY_AGAIN;
        };
        info!("[Init] user_id={}", @public(user_id));
        let folders = match get_all_sync_folders_for_sa_with_retry() {
            Ok(folders) => folders,
            Err(ret) => return ret,
        };
        let user = user_id.to_string();
        for folder in folders {
            let path = match sync_folder_manager::path_to_physical_path(&folder.path, &user) {
                Ok(path) => path,
                Err(ret) => {
                    warn!("[Init] skip invalid sync folder, path={}, ret={}",
                        @private(&folder.path), @public(ret));
                    continue;
                }
            };
            let index = sync_folder_manager::dentry_hash(&path);
            CloudDiskSyncFolder::get_instance().add_sync_folder(
                index,
                SyncFolderValue {
                    bundle_name: folder.bundle_name,
                    path,
                },
            );
        }

        PlaceholderTaskManager::get_instance().start_scheduler();
        crate::placeholder::clean_orphan_hydration_files(user_id);
        self.account_status_listener.prepare(user_id);
        if let Some(handler) = self
            .ability_handler
            .lock()
            .unwrap_or_else(|err| err.into_inner())
            .as_ref()
        {
            if !handler.listen_common_events() {
                error!("[Init] listen to common-event SA failed");
            }
        }
        let count = CloudDiskSyncFolder::get_instance().get_sync_folder_size();
        if count > 0 {
            DiskMonitor::get_instance().start_monitor(user_id);
        } else {
            self.unload_sa();
        }
        info!("[Init] completed, user_id={}, sync_folder_count={}", @public(user_id), @public(count));
        E_OK
    }

    pub(crate) fn wait_for_init(&self) -> i32 {
        let (handle, state) = {
            let init_task = self.init_task.lock().unwrap_or_else(|err| err.into_inner());
            let (Some(handle), Some(state)) = (init_task.handle.as_ref(), init_task.state.as_ref())
            else {
                error!("[WaitForInit] initialization task unavailable");
                return E_IPC_FAILED;
            };
            (ffrt::clone_task_handle(handle), Arc::clone(state))
        };
        // Do not hold startMutex_ while an IPC thread waits for initialization.
        ffrt::wait_task(&handle);
        let ret = state.result.load(Ordering::Acquire);
        let stopped = state.stopped.load(Ordering::Acquire);
        if stopped || ret != E_OK {
            error!("[WaitForInit] unavailable, stopped={}, init_result={}", @public(stopped), @public(ret));
            return E_IPC_FAILED;
        }
        E_OK
    }

    pub(crate) fn on_common_event_service_ready(&self) {
        self.account_status_listener.start();
    }

    pub(crate) fn stop(&self) {
        info!("[OnStop] begin");
        self.cancel_pending_unload();
        let mut init_task = self.init_task.lock().unwrap_or_else(|err| err.into_inner());
        if let Some(state) = &init_task.state {
            state.stopped.store(true, Ordering::Release);
        }
        if let Some(handle) = init_task.handle.as_ref() {
            ffrt::wait_task(handle);
        }
        init_task.handle = UniquePtr::null();
        drop(init_task);
        // Init may have scheduled an idle unload while OnStop was waiting.
        self.cancel_pending_unload();
        PlaceholderCallbackManager::get_instance().clear_all();
        PlaceholderTaskManager::get_instance().stop_scheduler();
        PlaceholderProgressManager::get_instance().drain();
        PlaceholderProgressManager::get_instance().clear();
        self.account_status_listener.stop();
        CloudDiskServiceCallbackManager::get_instance().clear_map();
        // Match C++ OnStop: leave the common-event SA listener with SAFWK.
        // The stopped account listener ignores any late SA notifications.
        *self
            .ability_handler
            .lock()
            .unwrap_or_else(|err| err.into_inner()) = None;
        // Prevent lazy cache reopen, then cancel scans before joining the monitor.
        CloudDiskSyncFolder::get_instance().clear_map();
        CloudDiskServiceSyncFolder::cloud_disk_service_clear_all();
        DiskMonitor::get_instance().stop_monitor();
        // An in-flight invalid-root event may have scheduled one last unload.
        self.cancel_pending_unload();
        info!("[OnStop] completed");
    }

    pub(crate) fn cancel_pending_unload(&self) {
        info!("[CancelPendingUnload] begin");
        let mut task_handle = self.unload_task_handle.lock().unwrap_or_else(|poisoned| {
            error!("[CancelPendingUnload] unload mutex poisoned, recovering");
            poisoned.into_inner()
        });
        if let Some(handle) = task_handle.as_ref() {
            let ret = ffrt::cancel_queue_task(handle);
            // C++ clears the handle even if the task has already started.
            *task_handle = UniquePtr::null();
            info!(
                "[CancelPendingUnload] cancel result={}, handle cleared",
                @public(ret),
            );
        } else {
            info!("[CancelPendingUnload] no pending task");
        }
    }

    pub(crate) fn unregister_for_sa(&self, path: &str, user_id: i32) -> i32 {
        let user = user_id.to_string();
        let sandbox_path =
            match sync_folder_manager::path_to_sandbox_path_by_physical_path(path, &user) {
                Ok(path) => path,
                Err(ret) => return ret,
            };
        info!("[UnregisterForSa] user_id={}, sandbox_path={}", @public(user_id), @private(&sandbox_path));
        let ret = ffi::sync_folder_manager::unregister_for_sa(&sandbox_path);
        if ret != E_OK {
            error!("[UnregisterForSa] manager unregister failed, ret={}", @public(ret));
            return ret;
        }
        let mnt_path = match sync_folder_manager::path_to_mnt_path_by_physical_path(path, &user) {
            Ok(path) => path,
            Err(ret) => return ret,
        };
        let index = sync_folder_manager::dentry_hash(path);
        PlaceholderTaskManager::get_instance().begin_unregister_sync_folder(index);
        sync_folder_manager::remove_placeholder_files_batch(&mnt_path);
        let Some(value) = CloudDiskSyncFolder::get_instance().get_sync_folder_value_by_index(index)
        else {
            PlaceholderTaskManager::get_instance().end_unregister_sync_folder(index);
            error!("[UnregisterForSa] sync folder not registered, index={}", @public(index));
            return E_SYNC_FOLDER_NOT_REGISTERED;
        };
        CloudDiskSyncFolder::get_instance().delete_sync_folder(index);
        CloudDiskServiceCallbackManager::get_instance()
            .unregister_sync_folder_map(&value.bundle_name, index);
        PlaceholderCallbackManager::get_instance().clear_by_sync_folder(&value.bundle_name, index);
        PlaceholderTaskManager::get_instance().end_unregister_sync_folder(index);
        info!("[UnregisterForSa] finished, index={}, bundle_name={}", @public(index), @private(&value.bundle_name));
        E_OK
    }

    fn unload_sa(&self) {
        if DiskMonitor::get_instance().stop_if_idle() {
            self.delay_unload_sa();
        }
    }

    pub(crate) fn delay_unload_sa(&self) {
        self.cancel_pending_unload();
        let mut handle = self
            .unload_task_handle
            .lock()
            .unwrap_or_else(|err| err.into_inner());
        *handle = ffrt::submit_delayed_task(
            || {
                if CloudDiskSyncFolder::get_instance().get_sync_folder_size() > 0 {
                    info!("[DelayUnloadSa] sync folder registered during delay, skip unload");
                    return;
                }
                let ret = SystemAbilityManager::unload_system_ability(CLOUD_DISK_SERVICE_SA_ID);
                if ret != E_OK {
                    error!(
                        "[UnloadSa] unload request failed, sa_id={}, ret={}",
                        @public(CLOUD_DISK_SERVICE_SA_ID),
                        @public(ret),
                    );
                } else {
                    info!(
                        "[UnloadSa] unload system ability requested, sa_id={}",
                        @public(CLOUD_DISK_SERVICE_SA_ID),
                    );
                }
            },
            UNLOAD_DELAY_MS * 1_000,
        );
        if handle.is_null() {
            error!("[DelayUnloadSa] submit failed");
        } else {
            info!("[DelayUnloadSa] submitted, delay_ms={}", @public(UNLOAD_DELAY_MS));
        }
    }
}

fn get_user_id_by_start_reason(reason_name: &str, reason_value: &str) -> Option<i32> {
    if reason_name == USER_UNLOCKED_REASON {
        // std::from_chars rejects leading '+', whitespace, trailing text and overflow.
        let user_id = reason_value
            .parse::<i32>()
            .ok()
            .filter(|id| *id >= 0 && !reason_value.starts_with('+'));
        if let Some(user_id) = user_id {
            if utils::is_user_verified(user_id) {
                return Some(user_id);
            }
        }
        error!("[GetUserIdByStartReason] invalid or unverified user, value={}", @private(reason_value));
        return None;
    }
    let mut user_id = utils::get_user_id();
    if user_id == 0 && utils::get_account_id(&mut user_id) != E_OK {
        return None;
    }
    Some(user_id)
}

fn get_all_sync_folders_for_sa_with_retry() -> Result<Vec<SyncFolderValue>, i32> {
    for retry in 0..=GET_SYNC_FOLDERS_MAX_RETRY_TIMES {
        match ffi::sync_folder_manager::get_all_sync_folders_for_sa() {
            Err(ret)
                if ret == GET_SYNC_FOLDERS_RETRY_ERR_CODE
                    && retry < GET_SYNC_FOLDERS_MAX_RETRY_TIMES =>
            {
                warn!("[Init] get sync folders failed, ret={}, retry={}", @public(ret), @public(retry + 1));
                std::thread::sleep(GET_SYNC_FOLDERS_RETRY_INTERVAL);
            }
            result => {
                match &result {
                    Ok(folders) => {
                        info!("[Init] got sync folders, count={}", @public(folders.len()))
                    }
                    Err(ret) => error!("[Init] get sync folders failed, ret={}", @public(ret)),
                }
                return result;
            }
        }
    }
    Err(GET_SYNC_FOLDERS_RETRY_ERR_CODE)
}

// C++ CheckPermissions currently ignores isSystemApp.
fn check_permissions(permission: &str, _is_system_app: bool) -> i32 {
    info!("[CheckPermissions] permission={}", @public(permission));
    if !permission.is_empty() && !utils::check_caller_permission(permission) {
        error!("[CheckPermissions] permission denied");
        return E_PERMISSION_DENIED;
    }
    info!("[CheckPermissions] permission check passed");
    E_OK
}

// C++ GetErrorNum maps errno to the per-file ErrorReason, not the API status.
fn get_error_num(error: i32) -> i32 {
    match error {
        libc::EDQUOT => error_reason::NO_SPACE_LEFT,
        libc::ERANGE => error_reason::OUT_OF_RANGE,
        libc::ENOENT => error_reason::NO_SUCH_FILE,
        _ => error_reason::NO_SYNC_STATE,
    }
}

fn set_file_sync_state(item: &FileSyncState, user_id: i32, sync_folder: &str) -> Result<(), i32> {
    let path =
        sync_folder_manager::path_to_mnt_path_by_sandbox_path(&item.path, &user_id.to_string())
            .map_err(|_| error_reason::NO_SUCH_FILE)?;
    let prefix = if sync_folder.ends_with('/') {
        sync_folder.to_owned()
    } else {
        format!("{sync_folder}/")
    };
    if !item.path.starts_with(&prefix) {
        return Err(error_reason::INVALID_ARGUMENT);
    }
    // C++ casts SyncState to uint8_t before checking SYNC_CONFLICTED.
    let state = item.state as u8;
    if state > SYNC_CONFLICTED {
        return Err(error_reason::OUT_OF_RANGE);
    }
    file_state::set_file_sync_state(Path::new(&path), state).map_err(|err| {
        error!("[SetFileSyncState] set xattr failed, path={}, error={}", @private(&path), @public(&err));
        get_error_num(err.raw_os_error().unwrap_or(libc::EIO))
    })
}

fn get_file_sync_state(path: &str, user_id: i32, sync_folder: &str) -> ResultList {
    let mut result = ResultList {
        path: path.to_owned(),
        ..ResultList::default()
    };
    let mnt_path =
        match sync_folder_manager::path_to_mnt_path_by_sandbox_path(path, &user_id.to_string()) {
            Ok(path) => path,
            Err(_) => {
                result.error = error_reason::NO_SUCH_FILE;
                return result;
            }
        };
    let prefix = if sync_folder.ends_with('/') {
        sync_folder.to_owned()
    } else {
        format!("{sync_folder}/")
    };
    if !path.starts_with(&prefix) {
        result.error = error_reason::INVALID_ARGUMENT;
        return result;
    }
    match fs::metadata(&mnt_path) {
        Ok(stat) if stat.is_dir() => {
            result.error = error_reason::NO_SYNC_STATE;
            return result;
        }
        Ok(_) => {}
        Err(err) => {
            error!("[GetFileSyncState] stat failed, path={}, error={}", @private(&mnt_path), @public(&err));
            result.error = get_error_num(err.raw_os_error().unwrap_or(libc::EIO));
            return result;
        }
    }
    let byte = match file_state::get_file_sync_state_byte(Path::new(&mnt_path), false) {
        Ok(byte) => byte,
        Err(err) => {
            error!("[GetFileSyncState] get xattr failed, path={}, error={}", @private(&mnt_path), @public(&err));
            result.error = get_error_num(err.raw_os_error().unwrap_or(libc::EIO));
            return result;
        }
    };
    let state = file_state::get_sync_state_from_file_sync_state(byte);
    if state > SYNC_CONFLICTED {
        result.error = error_reason::INVALID_ARGUMENT;
        return result;
    }
    result.is_success = true;
    result.state = i32::from(state);
    result
}

fn placeholder_user_id() -> i32 {
    let mut user_id = utils::get_user_id();
    if user_id == 0 {
        let _ = utils::get_account_id(&mut user_id);
    }
    user_id
}

fn check_placeholder_owner(physical_path: &str, bundle: &str) -> Result<u32, i32> {
    let index = sync_folder_manager::dentry_hash(physical_path);
    let Some(folder) = CloudDiskSyncFolder::get_instance().get_sync_folder_value_by_index(index)
    else {
        error!("[PlaceholderOwner] sync root is not registered, index={}", @public(index));
        return Err(E_SYNC_FOLDER_NOT_REGISTERED);
    };
    if folder.path != physical_path {
        error!("[PlaceholderOwner] registered path differs, index={}", @public(index));
        return Err(E_SYNC_FOLDER_NOT_REGISTERED);
    }
    if folder.bundle_name != bundle {
        error!("[PlaceholderOwner] bundle mismatch, index={}", @public(index));
        return Err(E_SYNC_FOLDER_PATH_UNAUTHORIZED);
    }
    Ok(index)
}

fn resolve_owned_sync_folder(sync_folder: &str) -> Result<(String, u32), i32> {
    let user_id = utils::get_user_id();
    let physical = sync_folder_manager::path_to_physical_path(sync_folder, &user_id.to_string())?;
    let bundle = utils::get_caller_bundle_name().map_err(|_| E_TRY_AGAIN)?;
    let index = check_placeholder_owner(&physical, &bundle)?;
    Ok((bundle, index))
}

fn query_placeholder_state(sync_folder: &str, relative_path: &str) -> Result<u8, i32> {
    if sync_folder.is_empty() || relative_path.is_empty() {
        return Err(E_INVALID_ARG);
    }
    let user = placeholder_user_id().to_string();
    let physical = sync_folder_manager::path_to_physical_path(sync_folder, &user)?;
    let bundle = utils::get_caller_bundle_name().map_err(|_| E_TRY_AGAIN)?;
    check_placeholder_owner(&physical, &bundle).map_err(|_| E_SYNC_FOLDER_NOT_REGISTERED)?;
    let mount_root = sync_folder_manager::path_to_mnt_path_by_physical_path(&physical, &user)?;
    placeholder_file::query_state(&mount_root, relative_path)
}

fn check_system_accessor_permission() -> Result<(), i32> {
    let ret = check_permissions(utils::PERM_CLOUD_DISK_SERVICE, true);
    if ret != E_OK {
        return Err(ret);
    }
    if !utils::is_system_app() {
        return Err(E_PERMISSION_SYSTEM);
    }
    Ok(())
}

fn resolve_placeholder_owner(sync_folder: &str) -> Result<(i32, String, u32), i32> {
    let user_id = placeholder_user_id();
    let bundle = utils::get_caller_bundle_name().map_err(|_| E_TRY_AGAIN)?;
    let physical = sync_folder_manager::path_to_physical_path(sync_folder, &user_id.to_string())?;
    let index = check_placeholder_owner(&physical, &bundle)?;
    Ok((user_id, bundle, index))
}

fn resolve_existing_placeholder_file(
    sync_folder: &str,
    relative_path: &str,
) -> Result<placeholder_file::ExistingFile, i32> {
    if sync_folder.is_empty() || relative_path.is_empty() {
        return Err(E_INVALID_ARG);
    }
    let (user_id, bundle, index) = resolve_placeholder_owner(sync_folder)?;
    placeholder_file::ExistingFile::resolve(sync_folder, relative_path, user_id, index, bundle)
}

fn log_placeholder_result<T>(operation: &str, result: Result<T, i32>) -> Result<T, i32> {
    match result {
        Ok(value) => {
            info!("[{}] completed, ret={}", @public(operation), @public(E_OK));
            Ok(value)
        }
        Err(ret) => {
            error!("[{}] failed, ret={}", @public(operation), @public(ret));
            Err(ret)
        }
    }
}

impl ICloudDiskService for CloudDiskService {
    fn register_sync_folder_changes_inner(&self, sync_folder: &str, remote: &RemoteObj) -> i32 {
        info!(
            "[register_sync_folder_changes_inner] sync_folder={}, remote.is_proxy={}, remote.is_dead={}",
            @private(sync_folder),
            @public(remote.is_proxy()),
            @public(remote.is_dead()),
        );
        // RemoteObj is non-null: the IPC stub rejects a missing remote object.
        let user_id = utils::get_user_id();
        let path =
            match sync_folder_manager::path_to_physical_path(sync_folder, &user_id.to_string()) {
                Ok(path) => path,
                Err(ret) => return ret,
            };
        let bundle_name = match utils::get_caller_bundle_name() {
            Ok(name) => name,
            Err(ret) => {
                error!("[RegisterSyncFolderChanges] get bundle name failed, ret={}", @public(ret));
                return E_TRY_AGAIN;
            }
        };
        let index = sync_folder_manager::dentry_hash(path);
        if !CloudDiskSyncFolder::get_instance()
            .get_sync_folder_value_by_index(index)
            .is_some_and(|folder| folder.bundle_name == bundle_name)
        {
            error!("[RegisterSyncFolderChanges] sync folder is not registered for caller, index={}", @public(index));
            return E_SYNC_FOLDER_NOT_REGISTERED;
        }
        let callbacks = CloudDiskServiceCallbackManager::get_instance();
        if !callbacks.register_sync_folder_map(&bundle_name, index, remote, user_id) {
            return E_LISTENER_ALREADY_REGISTERED;
        }
        CloudDiskServiceSyncFolder::register_sync_folder_changes(user_id, index);
        callbacks.add_callback(&bundle_name, remote);
        info!("[RegisterSyncFolderChanges] completed, user_id={}, index={}, bundle_name={}",
            @public(user_id), @public(index), @private(&bundle_name));
        E_OK
    }

    fn unregister_sync_folder_changes_inner(&self, sync_folder: &str) -> i32 {
        info!(
            "[unregister_sync_folder_changes_inner] sync_folder={}",
            @private(sync_folder),
        );
        let user_id = utils::get_user_id();
        let path =
            match sync_folder_manager::path_to_physical_path(sync_folder, &user_id.to_string()) {
                Ok(path) => path,
                Err(ret) => return ret,
            };
        let bundle_name = match utils::get_caller_bundle_name() {
            Ok(name) => name,
            Err(ret) => {
                error!("[UnregisterSyncFolderChanges] get bundle name failed, ret={}", @public(ret));
                return E_TRY_AGAIN;
            }
        };
        let index = sync_folder_manager::dentry_hash(path);
        if !CloudDiskSyncFolder::get_instance()
            .get_sync_folder_value_by_index(index)
            .is_some_and(|folder| folder.bundle_name == bundle_name)
        {
            error!("[UnregisterSyncFolderChanges] sync folder is not registered for caller, index={}", @public(index));
            return E_SYNC_FOLDER_NOT_REGISTERED;
        }
        if !CloudDiskServiceCallbackManager::get_instance()
            .unregister_sync_folder_for_changes_map(&bundle_name, index)
        {
            return E_LISTENER_NOT_REGISTERED;
        }
        CloudDiskServiceSyncFolder::unregister_sync_folder_changes(user_id, index);
        info!("[UnregisterSyncFolderChanges] completed, user_id={}, index={}, bundle_name={}",
            @public(user_id), @public(index), @private(&bundle_name));
        E_OK
    }

    fn register_callback_table_inner(&self, sync_folder: &str, remote: CallbackRemote) -> i32 {
        info!("[RegisterCallbackTableInner] sync_folder={}", @private(sync_folder));
        let (bundle, index) = match resolve_owned_sync_folder(sync_folder) {
            Ok(owner) => owner,
            Err(ret) => return ret,
        };
        let ret = PlaceholderCallbackManager::get_instance()
            .register_callback_table(&bundle, index, remote);
        info!("[RegisterCallbackTableInner] bundle_name={}, index={}, ret={}",
            @private(&bundle), @public(index), @public(ret));
        ret
    }

    fn unregister_callback_table_inner(&self, sync_folder: &str) -> i32 {
        info!("[UnregisterCallbackTableInner] sync_folder={}", @private(sync_folder));
        let (bundle, index) = match resolve_owned_sync_folder(sync_folder) {
            Ok(owner) => owner,
            Err(ret) => return ret,
        };
        let ret =
            PlaceholderCallbackManager::get_instance().unregister_callback_table(&bundle, index);
        info!("[UnregisterCallbackTableInner] bundle_name={}, index={}, ret={}",
            @private(&bundle), @public(index), @public(ret));
        ret
    }

    fn get_sync_folder_changes_inner(
        &self,
        sync_folder: &str,
        count: u64,
        start_usn: u64,
        result: &mut ChangesResult,
    ) -> i32 {
        info!(
            "[get_sync_folder_changes_inner] sync_folder={}, count={}, start_usn={}",
            @private(sync_folder),
            @public(count),
            @public(start_usn),
        );
        if count > GET_SYNC_FOLDER_CHANGE_MAX {
            error!("[GetSyncFolderChanges] invalid count={}", @public(count));
            return E_INVALID_ARG;
        }
        let user_id = utils::get_user_id();
        let path =
            match sync_folder_manager::path_to_physical_path(sync_folder, &user_id.to_string()) {
                Ok(path) => path,
                Err(ret) => return ret,
            };
        let bundle_name = match utils::get_caller_bundle_name() {
            Ok(name) => name,
            Err(ret) => {
                error!("[GetSyncFolderChanges] get bundle name failed, ret={}", @public(ret));
                return E_TRY_AGAIN;
            }
        };
        let index = sync_folder_manager::dentry_hash(path);
        if !CloudDiskSyncFolder::get_instance()
            .get_sync_folder_value_by_index(index)
            .is_some_and(|folder| folder.bundle_name == bundle_name)
        {
            error!("[GetSyncFolderChanges] sync folder is not registered for caller, index={}", @public(index));
            return E_SYNC_FOLDER_NOT_REGISTERED;
        }
        let ret = CloudDiskServiceSyncFolder::get_sync_folder_changes(
            user_id, index, start_usn, count, result,
        );
        info!("[GetSyncFolderChanges] completed, index={}, ret={}, count={}, next_usn={}, is_eof={}",
            @public(index), @public(ret), @public(result.changes_data.len()), @public(result.next_usn), @public(result.is_eof));
        ret
    }

    fn set_file_sync_states_inner(
        &self,
        sync_folder: &str,
        states: &[FileSyncState],
        result: &mut Vec<FailedList>,
    ) -> i32 {
        info!(
            "[set_file_sync_states_inner] sync_folder={}, states_count={}",
            @private(sync_folder),
            @public(states.len()),
        );
        if states.is_empty() || states.len() > GET_FILE_SYNC_MAX {
            error!("[SetFileSyncStates] invalid count={}", @public(states.len()));
            return E_INVALID_ARG;
        }
        let user_id = utils::get_user_id();
        let path =
            match sync_folder_manager::path_to_physical_path(sync_folder, &user_id.to_string()) {
                Ok(path) => path,
                Err(ret) => return ret,
            };
        let bundle_name = match utils::get_caller_bundle_name() {
            Ok(name) => name,
            Err(ret) => {
                error!("[SetFileSyncStates] get bundle name failed, ret={}", @public(ret));
                return E_TRY_AGAIN;
            }
        };
        let index = sync_folder_manager::dentry_hash(&path);
        if !CloudDiskSyncFolder::get_instance()
            .get_sync_folder_value_by_index(index)
            .is_some_and(|folder| folder.bundle_name == bundle_name)
        {
            error!("[SetFileSyncStates] sync folder is not registered for caller, index={}", @public(index));
            return E_SYNC_FOLDER_NOT_REGISTERED;
        }
        for (index, item) in states.iter().enumerate() {
            info!(
                "[set_file_sync_states_inner] states[{}].path={}, state={}",
                @public(index),
                @private(&item.path),
                @public(item.state),
            );
            if let Err(error) = set_file_sync_state(item, user_id, sync_folder) {
                warn!("[SetFileSyncStates] item failed, path={}, error={}", @private(&item.path), @public(error));
                result.push(FailedList {
                    path: item.path.clone(),
                    error,
                });
            }
        }
        info!("[SetFileSyncStates] completed, index={}, failed_count={}", @public(index), @public(result.len()));
        E_OK
    }

    fn get_file_sync_states_inner(
        &self,
        sync_folder: &str,
        paths: &[String],
        result: &mut Vec<ResultList>,
    ) -> i32 {
        info!(
            "[get_file_sync_states_inner] sync_folder={}, paths_count={}",
            @private(sync_folder),
            @public(paths.len()),
        );
        if paths.is_empty() || paths.len() > GET_FILE_SYNC_MAX {
            error!("[GetFileSyncStates] invalid count={}", @public(paths.len()));
            return E_INVALID_ARG;
        }
        let user_id = utils::get_user_id();
        let path =
            match sync_folder_manager::path_to_physical_path(sync_folder, &user_id.to_string()) {
                Ok(path) => path,
                Err(ret) => return ret,
            };
        let bundle_name = match utils::get_caller_bundle_name() {
            Ok(name) => name,
            Err(ret) => {
                error!("[GetFileSyncStates] get bundle name failed, ret={}", @public(ret));
                return E_TRY_AGAIN;
            }
        };
        let index = sync_folder_manager::dentry_hash(&path);
        if !CloudDiskSyncFolder::get_instance()
            .get_sync_folder_value_by_index(index)
            .is_some_and(|folder| folder.bundle_name == bundle_name)
        {
            error!("[GetFileSyncStates] sync folder is not registered for caller, index={}", @public(index));
            return E_SYNC_FOLDER_NOT_REGISTERED;
        }
        for (item_index, path) in paths.iter().enumerate() {
            info!(
                "[get_file_sync_states_inner] paths[{}]={}",
                @public(item_index),
                @private(path),
            );
            let item = get_file_sync_state(path, user_id, sync_folder);
            info!("[GetFileSyncStates] path={}, is_success={}, state={}, error={}",
                @private(path), @public(item.is_success), @public(item.state), @public(item.error));
            result.push(item);
        }
        info!("[GetFileSyncStates] completed, index={}, result_count={}", @public(index), @public(result.len()));
        E_OK
    }

    fn create_placeholder_file_inner(
        &self,
        sync_folder: &str,
        relative_path: &str,
        info: &PlaceholderInfo,
        custom_info: &PlaceholderCustomInfo,
    ) -> i32 {
        info!("[CreatePlaceholderFileInner] sync_folder={}, relative_path={}, size={}, atime_ms={}, mtime_ms={}, custom_size={}",
            @private(sync_folder), @private(relative_path), @public(info.logical_size),
            @public(info.atime_ms), @public(info.mtime_ms), @public(custom_info.data.len()));
        let result = (|| {
            placeholder_file::validate_params(sync_folder, relative_path, info, custom_info)?;
            let user_id = utils::get_user_id().to_string();
            let physical = sync_folder_manager::path_to_physical_path(sync_folder, &user_id)?;
            let bundle = utils::get_caller_bundle_name().map_err(|_| E_TRY_AGAIN)?;
            check_placeholder_owner(&physical, &bundle)
                .map_err(|_| E_SYNC_FOLDER_NOT_REGISTERED)?;
            placeholder_file::create(sync_folder, relative_path, &user_id, info, custom_info)
        })();
        let ret = result.map_or_else(|ret| ret, |()| E_OK);
        info!("[CreatePlaceholderFileInner] completed, ret={}", @public(ret));
        ret
    }

    fn is_placeholder_file_inner(&self, sync_folder: &str, path: &str, result: &mut bool) -> i32 {
        info!("[IsPlaceholderFileInner] sync_folder={}, path={}",
            @private(sync_folder), @private(path));
        *result = false;
        match log_placeholder_result(
            "IsPlaceholderFileInner",
            query_placeholder_state(sync_folder, path),
        ) {
            Ok(state) => {
                *result = state != file_state::NONE;
                debug!("[IsPlaceholderFileInner] state={}, is_placeholder={}", @public(state), @public(*result));
                E_OK
            }
            Err(ret) => ret,
        }
    }

    fn register_sync_folder_inner(&self, user_id: i32, bundle_name: &str, path: &str) -> i32 {
        info!(
            "[register_sync_folder_inner] user_id={}, bundle_name={}, path={}",
            @public(user_id),
            @public(bundle_name),
            @private(path),
        );
        self.cancel_pending_unload();
        let ret = check_permissions(utils::PERM_CLOUD_DISK_SERVICE, true);
        if ret != E_OK {
            error!("[register_sync_folder_inner] stage=permission, user_id={}, ret={}", @public(user_id), @public(ret));
            return ret;
        }

        let register_sync_folder = match sync_folder_manager::path_to_physical_path(
            path,
            &user_id.to_string(),
        ) {
            Ok(physical_path) => physical_path,
            Err(ret) => {
                error!("[register_sync_folder_inner] get physical path failed, ret={}", @public(ret));
                return ret;
            }
        };
        let sync_folder_index = sync_folder_manager::dentry_hash(&register_sync_folder);
        info!(
            "[register_sync_folder_inner] physical_path={}, sync_folder_index={}",
            @private(&register_sync_folder),
            @public(sync_folder_index),
        );

        let ret = CloudDiskServiceSyncFolder::register_sync_folder(
            user_id,
            sync_folder_index,
            &register_sync_folder,
        );
        if ret != E_OK {
            error!("[register_sync_folder_inner] stage=register-cache, user_id={}, index={}, ret={}",
                @public(user_id), @public(sync_folder_index), @public(ret));
            // Re-arm the idle unload if rolling back this registration left the SA empty.
            if CloudDiskSyncFolder::get_instance().get_sync_folder_size() == 0 {
                self.delay_unload_sa();
            }
            return ret;
        }
        let value = SyncFolderValue {
            bundle_name: bundle_name.to_owned(),
            path: register_sync_folder,
        };
        CloudDiskSyncFolder::get_instance().add_sync_folder(sync_folder_index, value);
        // Publish the root before checking the worker, so a concurrent last-root removal
        // either sees this root or stops the old worker before we request monitoring.
        DiskMonitor::get_instance().start_monitor(user_id);
        info!("[register_sync_folder_inner] finished, user_id={}, index={}, ret={}",
            @public(user_id), @public(sync_folder_index), @public(E_OK));
        E_OK
    }

    fn unregister_sync_folder_inner(&self, user_id: i32, bundle_name: &str, path: &str) -> i32 {
        info!(
            "[unregister_sync_folder_inner] user_id={}, bundle_name={}, path={}",
            @public(user_id),
            @public(bundle_name),
            @private(path),
        );
        let ret = check_permissions(utils::PERM_CLOUD_DISK_SERVICE, true);
        if ret != E_OK {
            return ret;
        }
        let user = user_id.to_string();
        let physical_path = match sync_folder_manager::path_to_physical_path(path, &user) {
            Ok(path) => path,
            Err(ret) => {
                error!("[unregister_sync_folder_inner] get physical path failed, ret={}", @public(ret));
                return ret;
            }
        };
        let index = sync_folder_manager::dentry_hash(&physical_path);
        let mnt_path = match sync_folder_manager::path_to_mnt_path_by_sandbox_path(path, &user) {
            Ok(path) => path,
            Err(ret) => {
                error!("[unregister_sync_folder_inner] get mnt path failed, ret={}", @public(ret));
                return ret;
            }
        };
        info!("[unregister_sync_folder_inner] index={}, physical_path={}, mnt_path={}",
            @public(index), @private(&physical_path), @private(&mnt_path));
        let ret = CloudDiskServiceSyncFolder::unregister_sync_folder(user_id, index);
        if ret != E_OK {
            error!("[unregister_sync_folder_inner] unregister cache failed, ret={}", @public(ret));
            return ret;
        }
        CloudDiskSyncFolder::get_instance().delete_sync_folder(index);
        CloudDiskServiceCallbackManager::get_instance()
            .unregister_sync_folder_map(bundle_name, index);
        PlaceholderCallbackManager::get_instance().clear_by_sync_folder(bundle_name, index);
        PlaceholderTaskManager::get_instance().begin_unregister_sync_folder(index);
        sync_folder_manager::remove_placeholder_files_batch(&mnt_path);
        PlaceholderTaskManager::get_instance().end_unregister_sync_folder(index);
        self.unload_sa();
        info!("[unregister_sync_folder_inner] finished, index={}", @public(index));
        E_OK
    }

    fn unregister_for_sa_inner(&self, path: &str) -> i32 {
        info!(
            "[unregister_for_sa_inner] path={}",
            @private(path),
        );
        let mut user_id = utils::get_user_id();
        if user_id == 0 {
            // C++ uses the output user ID without propagating GetAccountId's status.
            let _ = utils::get_account_id(&mut user_id);
        }
        let ret = self.unregister_for_sa(path, user_id);
        if ret == E_OK {
            self.unload_sa();
        }
        ret
    }

    fn convert_placeholder_to_file_inner(&self, sync_folder: &str, relative_path: &str) -> i32 {
        info!("[ConvertPlaceholderToFileInner] sync_folder={}, relative_path={}",
            @private(sync_folder), @private(relative_path));
        let result = resolve_existing_placeholder_file(sync_folder, relative_path)
            .and_then(|file| file.convert_to_file());
        log_placeholder_result("ConvertPlaceholderToFileInner", result)
            .err()
            .unwrap_or(E_OK)
    }

    fn mark_file_as_placeholder_inner(&self, sync_folder: &str, relative_path: &str) -> i32 {
        info!("[MarkFileAsPlaceholderInner] sync_folder={}, relative_path={}",
            @private(sync_folder), @private(relative_path));
        let result = resolve_existing_placeholder_file(sync_folder, relative_path)
            .and_then(|file| file.change_state(placeholder_file::StateTransition::Mark));
        log_placeholder_result("MarkFileAsPlaceholderInner", result)
            .err()
            .unwrap_or(E_OK)
    }

    fn unmark_placeholder_file_inner(&self, sync_folder: &str, relative_path: &str) -> i32 {
        info!("[UnmarkPlaceholderFileInner] sync_folder={}, relative_path={}",
            @private(sync_folder), @private(relative_path));
        let result = resolve_existing_placeholder_file(sync_folder, relative_path)
            .and_then(|file| file.change_state(placeholder_file::StateTransition::Unmark));
        log_placeholder_result("UnmarkPlaceholderFileInner", result)
            .err()
            .unwrap_or(E_OK)
    }

    fn start_hydration_inner(&self, sync_folder: &str, relative_path: &str, priority: i32) -> i32 {
        info!("[StartHydrationInner] sync_folder={}, relative_path={}, priority={}",
            @private(sync_folder), @private(relative_path), @public(priority));
        if !(0..=2).contains(&priority) {
            return E_INVALID_ARG;
        }
        let result =
            resolve_existing_placeholder_file(sync_folder, relative_path).and_then(|file| {
                PlaceholderTaskManager::get_instance().create_task(file, priority, None)
            });
        log_placeholder_result("StartHydrationInner", result)
            .err()
            .unwrap_or(E_OK)
    }

    fn cancel_hydration_inner(&self, sync_folder: &str, relative_path: &str) -> i32 {
        info!("[CancelHydrationInner] sync_folder={}, relative_path={}",
            @private(sync_folder), @private(relative_path));
        if sync_folder.is_empty() || relative_path.is_empty() {
            return E_INVALID_ARG;
        }
        // Cancellation still works after the target file has been moved or deleted.
        let result = resolve_placeholder_owner(sync_folder).and_then(|(_, _, index)| {
            placeholder_file::validate_relative_path(relative_path)?;
            PlaceholderTaskManager::get_instance().cancel_task(
                sync_folder,
                relative_path,
                index,
                None,
            )
        });
        log_placeholder_result("CancelHydrationInner", result)
            .err()
            .unwrap_or(E_OK)
    }

    fn execute_inner(&self, request: &CallbackExecuteRequest) -> i32 {
        debug!("[ExecuteInner] sync_folder={}, file_path={}, key={:02x?}, type={}, offset={}, size={}, total_size={}, complete={}",
            @private(&request.sync_folder), @private(&request.file_path), @private(&request.req_key),
            @public(request.callback_type), @public(request.offset), @public(request.size),
            @public(request.total_size), @public(request.is_complete));
        if request.req_key.is_empty() {
            return E_INVALID_ARG;
        }
        let Ok((bundle, index)) = resolve_owned_sync_folder(&request.sync_folder) else {
            return E_CALLBACK_NOT_REGISTERED;
        };
        if !PlaceholderCallbackManager::get_instance().is_callback_registered(&bundle, index) {
            return E_CALLBACK_NOT_REGISTERED;
        }
        match PlaceholderTaskManager::get_instance().execute(&bundle, index, request) {
            Ok(()) => E_OK,
            Err(ret) => {
                warn!("[ExecuteInner] failed, index={}, ret={}", @private(index), @public(ret));
                ret
            }
        }
    }

    fn dehydrate_inner(&self, sync_folder: &str, relative_path: &str) -> i32 {
        info!("[DehydrateInner] sync_folder={}, relative_path={}",
            @private(sync_folder), @private(relative_path));
        let result = resolve_existing_placeholder_file(sync_folder, relative_path)
            .and_then(|file| file.dehydrate());
        log_placeholder_result("DehydrateInner", result)
            .err()
            .unwrap_or(E_OK)
    }

    fn update_placeholder_inner(
        &self,
        sync_folder: &str,
        relative_path: &str,
        metadata: &PlaceholderInfo,
        custom_info: &PlaceholderCustomInfo,
    ) -> i32 {
        info!("[UpdatePlaceholderInner] sync_folder={}, relative_path={}, size={}, atime_ms={}, mtime_ms={}, custom_size={}",
            @private(sync_folder), @private(relative_path), @public(metadata.logical_size),
            @public(metadata.atime_ms), @public(metadata.mtime_ms), @public(custom_info.data.len()));
        let result =
            placeholder_file::validate_params(sync_folder, relative_path, metadata, custom_info)
                .and_then(|()| resolve_existing_placeholder_file(sync_folder, relative_path))
                .and_then(|file| file.update(metadata, custom_info));
        log_placeholder_result("UpdatePlaceholderInner", result)
            .err()
            .unwrap_or(E_OK)
    }

    fn get_placeholder_custom_info_inner(
        &self,
        sync_folder: &str,
        relative_path: &str,
        custom_info: &mut PlaceholderCustomInfo,
    ) -> i32 {
        info!("[GetPlaceholderCustomInfoInner] sync_folder={}, relative_path={}",
            @private(sync_folder), @private(relative_path));
        custom_info.data.clear();
        let result = resolve_existing_placeholder_file(sync_folder, relative_path)
            .and_then(|file| file.custom_info());
        match log_placeholder_result("GetPlaceholderCustomInfoInner", result) {
            Ok(data) => {
                info!("[GetPlaceholderCustomInfoInner] custom_size={}", @public(data.len()));
                custom_info.data = data;
                E_OK
            }
            Err(ret) => ret,
        }
    }

    fn start_hydration_by_path_inner(
        &self,
        path: &str,
        callback_type: i32,
        priority: i32,
        accessor_id: u64,
    ) -> i32 {
        info!("[StartHydrationByPathInner] path={}, callback_type={}, priority={}, accessor_id={}",
            @private(path), @public(callback_type), @public(priority), @private(accessor_id));
        let result = check_system_accessor_permission()
            .and_then(|()| HydrateProgressOwner::calling(accessor_id))
            .and_then(|owner| {
                system_accessor::start_hydration(path, callback_type, priority, owner)
            });
        log_placeholder_result("StartHydrationByPathInner", result)
            .err()
            .unwrap_or(E_OK)
    }

    fn dehydrate_file_by_path_inner(&self, path: &str) -> i32 {
        info!("[DehydrateFileByPathInner] path={}", @private(path));
        let result =
            check_system_accessor_permission().and_then(|()| system_accessor::dehydrate(path));
        log_placeholder_result("DehydrateFileByPathInner", result)
            .err()
            .unwrap_or(E_OK)
    }

    fn register_progress_callback_inner(&self, accessor_id: u64, remote: CallbackRemote) -> i32 {
        info!("[RegisterProgressCallbackInner] accessor_id={}", @private(accessor_id));
        let result = check_system_accessor_permission()
            .and_then(|()| HydrateProgressOwner::calling(accessor_id))
            .and_then(|owner| {
                PlaceholderProgressManager::get_instance().register(
                    owner,
                    system_accessor::resolve_user()?,
                    remote,
                )
            });
        log_placeholder_result("RegisterProgressCallbackInner", result)
            .err()
            .unwrap_or(E_OK)
    }

    fn unregister_progress_callback_inner(&self, accessor_id: u64) -> i32 {
        info!("[UnregisterProgressCallbackInner] accessor_id={}", @private(accessor_id));
        let result = check_system_accessor_permission()
            .and_then(|()| HydrateProgressOwner::calling(accessor_id))
            .and_then(|owner| PlaceholderProgressManager::get_instance().unregister(owner));
        log_placeholder_result("UnregisterProgressCallbackInner", result)
            .err()
            .unwrap_or(E_OK)
    }

    fn get_placeholder_state_inner(
        &self,
        sync_folder: &str,
        relative_path: &str,
        result: &mut i32,
    ) -> i32 {
        info!("[GetPlaceholderStateInner] sync_folder={}, relative_path={}",
            @private(sync_folder), @private(relative_path));
        *result = i32::from(file_state::NONE);
        let state = query_placeholder_state(sync_folder, relative_path).and_then(|state| {
            if state > file_state::FULLY_HYDRATED {
                error!("[GetPlaceholderStateInner] invalid stored state={}", @public(state));
                return Err(E_INVALID_PLACEHOLDER_STATE);
            }
            Ok(state)
        });
        match log_placeholder_result("GetPlaceholderStateInner", state) {
            Ok(state) => {
                *result = i32::from(state);
                info!("[GetPlaceholderStateInner] state={}", @public(state));
                E_OK
            }
            Err(ret) => ret,
        }
    }

    fn register_sync_folder_changes_with_events_inner(
        &self,
        sync_folder: &str,
        operation_types: &[u64],
        remote: &RemoteObj,
    ) -> i32 {
        info!(
            "[register_sync_folder_changes_with_events_inner] sync_folder={}, operation_types_count={}",
            @private(sync_folder), @public(operation_types.len()),
        );
        if operation_types.is_empty() {
            error!("[RegisterSyncFolderChangesWithEvents] operation types is empty");
            return E_INVALID_ARG;
        }
        // C++ OperationType::OPERATION_MAX = 8; SYNC_FOLDER_INVALID = 5.
        const OPERATION_MAX: u64 = 8;
        const SYNC_FOLDER_INVALID: u8 = 5;
        let mut type_set: HashSet<u8> = HashSet::new();
        for &t in operation_types {
            if t >= OPERATION_MAX {
                error!("[RegisterSyncFolderChangesWithEvents] invalid operation type={}", @public(t));
                return E_INVALID_ARG;
            }
            type_set.insert(t as u8);
        }
        type_set.insert(SYNC_FOLDER_INVALID);
        let user_id = utils::get_user_id();
        let path =
            match sync_folder_manager::path_to_physical_path(sync_folder, &user_id.to_string()) {
                Ok(path) => path,
                Err(ret) => return ret,
            };
        let bundle_name = match utils::get_caller_bundle_name() {
            Ok(name) => name,
            Err(ret) => {
                error!("[RegisterSyncFolderChangesWithEvents] get bundle name failed, ret={}", @public(ret));
                return E_TRY_AGAIN;
            }
        };
        let index = sync_folder_manager::dentry_hash(path);
        if !CloudDiskSyncFolder::get_instance()
            .get_sync_folder_value_by_index(index)
            .is_some_and(|folder| folder.bundle_name == bundle_name)
        {
            error!("[RegisterSyncFolderChangesWithEvents] sync folder not registered for caller, index={}", @public(index));
            return E_SYNC_FOLDER_NOT_REGISTERED;
        }
        let callbacks = CloudDiskServiceCallbackManager::get_instance();
        if !callbacks.register_sync_folder_map_with_events(
            &bundle_name, index, remote, user_id, type_set,
        ) {
            return E_LISTENER_ALREADY_REGISTERED;
        }
        CloudDiskServiceSyncFolder::register_sync_folder_changes(user_id, index);
        callbacks.add_callback(&bundle_name, remote);
        info!("[RegisterSyncFolderChangesWithEvents] completed, user_id={}, index={}, bundle_name={}",
            @public(user_id), @public(index), @private(&bundle_name));
        E_OK
    }

    fn get_sync_folder_changes_with_events_inner(
        &self,
        sync_folder: &str,
        count: u64,
        start_usn: u64,
        operation_types: &[u64],
        result: &mut ChangesResult,
    ) -> i32 {
        info!(
            "[get_sync_folder_changes_with_events_inner] sync_folder={}, count={}, start_usn={}, operation_types_count={}",
            @private(sync_folder), @public(count), @public(start_usn), @public(operation_types.len()),
        );
        if count > GET_SYNC_FOLDER_CHANGE_MAX {
            error!("[GetSyncFolderChangesWithEvents] invalid count={}", @public(count));
            return E_INVALID_ARG;
        }
        if operation_types.is_empty() {
            error!("[GetSyncFolderChangesWithEvents] operation types is empty");
            return E_INVALID_ARG;
        }
        const OPERATION_MAX: u64 = 8;
        const SYNC_FOLDER_INVALID: u8 = 5;
        let mut type_set: HashSet<u8> = HashSet::new();
        for &t in operation_types {
            if t >= OPERATION_MAX {
                error!("[GetSyncFolderChangesWithEvents] invalid operation type={}", @public(t));
                return E_INVALID_ARG;
            }
            type_set.insert(t as u8);
        }
        type_set.insert(SYNC_FOLDER_INVALID);
        let user_id = utils::get_user_id();
        let path =
            match sync_folder_manager::path_to_physical_path(sync_folder, &user_id.to_string()) {
                Ok(path) => path,
                Err(ret) => return ret,
            };
        let bundle_name = match utils::get_caller_bundle_name() {
            Ok(name) => name,
            Err(ret) => {
                error!("[GetSyncFolderChangesWithEvents] get bundle name failed, ret={}", @public(ret));
                return E_TRY_AGAIN;
            }
        };
        let index = sync_folder_manager::dentry_hash(path);
        if !CloudDiskSyncFolder::get_instance()
            .get_sync_folder_value_by_index(index)
            .is_some_and(|folder| folder.bundle_name == bundle_name)
        {
            error!("[GetSyncFolderChangesWithEvents] sync folder not registered for caller, index={}", @public(index));
            return E_SYNC_FOLDER_NOT_REGISTERED;
        }
        let ret = CloudDiskServiceSyncFolder::get_sync_folder_changes_with_events(
            user_id, index, start_usn, count, &type_set, result,
        );
        info!("[GetSyncFolderChangesWithEvents] completed, index={}, ret={}, count={}, next_usn={}, is_eof={}",
            @public(index), @public(ret), @public(result.changes_data.len()), @public(result.next_usn), @public(result.is_eof));
        ret
    }
}
