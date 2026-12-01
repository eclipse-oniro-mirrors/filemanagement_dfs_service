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
#include "daemonstubpermissiondenied_fuzzer.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <fuzzer/FuzzedDataProvider.h>

#include "copy/ipc_wrapper.h"
#include "daemon_stub.h"
#include "dfs_error.h"
#include "distributed_file_daemon_ipc_interface_code.h"
#include "dfsu_access_token_helper.h"
#include "ipc_skeleton.h"
#include "message_option.h"
#include "message_parcel.h"
#include "securec.h"
#include "utils_log.h"

namespace {
constexpr pid_t DFS_UID = 1009;
constexpr int32_t DATA_UID = 3012;
constexpr pid_t INVALID_UID = 0;

constexpr uint8_t MODE_ALL_DENIED = 0;
constexpr uint8_t MODE_SECOND_TIER_DENIED = 1;
constexpr uint8_t MODE_NON_LOCAL = 2;
constexpr uint8_t MODE_SKIP_INTERFACE_TOKEN = 3;
constexpr uint8_t MODE_COUNT = 4;

// Mode-controlled IPC state. Toggled per fuzz invocation based on fuzz input.
bool g_isLocalCalling = true;
pid_t g_dcallingUid = INVALID_UID;
pid_t g_callingAppUid = INVALID_UID;
bool g_checkCallerPermission = false;
} // namespace

namespace OHOS {
#ifdef CONFIG_IPC_SINGLE
using namespace IPC_SINGLE;
#endif
pid_t IPCSkeleton::GetCallingAppUid()
{
    return g_callingAppUid;
}

pid_t IPCSkeleton::GetDCallingUid()
{
    return g_dcallingUid;
}

bool IPCSkeleton::IsLocalCalling()
{
    return g_isLocalCalling;
}
} // namespace OHOS

namespace OHOS::FileManagement {
bool DfsuAccessTokenHelper::CheckCallerPermission(const std::string &permissionName)
{
    return g_checkCallerPermission;
}
} // namespace OHOS::FileManagement

namespace OHOS {
using namespace OHOS::Storage::DistributedFile;

class DaemonStubImpl : public DaemonStub {
public:
    DaemonStubImpl() = default;
    ~DaemonStubImpl() override {}

    int32_t ConnectDfs(const std::string &networkId) override { return 0; }
    int32_t DisconnectDfs(const std::string &networkId) override { return 0; }
    int32_t OpenP2PConnectionEx(const std::string &networkId, sptr<IFileDfsListener> remoteReverseObj) override
    {
        return 0;
    }
    int32_t CloseP2PConnectionEx(const std::string &networkId) override { return 0; }
    int32_t PrepareSession(const std::string &srcUri,
                           const std::string &dstUri,
                           const std::string &srcDeviceId,
                           const sptr<IRemoteObject> &listener,
                           HmdfsInfo &info) override
    {
        return 0;
    }
    int32_t CancelCopyTask(const std::string &sessionName) override { return 0; }
    int32_t CancelCopyTask(const std::string &srcUri, const std::string &dstUri) override { return 0; }
    int32_t RequestSendFile(const std::string &srcUri,
                            const std::string &dstPath,
                            const std::string &remoteDeviceId,
                            const std::string &sessionName) override
    {
        return 0;
    }
    int32_t RequestSendFileACL(const std::string &srcUri,
                               const std::string &dstPath,
                               const std::string &remoteDeviceId,
                               const std::string &sessionName,
                               const AccountInfo &callerAccountInfo) override
    {
        return 0;
    }
    int32_t GetRemoteCopyInfo(const std::string &srcUri, bool &isFile, bool &isDir) override { return 0; }
    int32_t GetRemoteCopyInfoACL(const std::string &srcUri,
                                 bool &isFile,
                                 bool &isDir,
                                 const AccountInfo &callerAccountInfo) override
    {
        return 0;
    }
    int32_t PushAsset(int32_t userId,
                      const sptr<AssetObj> &assetObj,
                      const sptr<IAssetSendCallback> &sendCallback) override
    {
        return 0;
    }
    int32_t RegisterAssetCallback(const sptr<IAssetRecvCallback> &recvCallback) override { return 0; }
    int32_t UnRegisterAssetCallback(const sptr<IAssetRecvCallback> &recvCallback) override { return 0; }
    int32_t GetDfsUrisDirFromLocal(const std::vector<std::string> &uriList,
                                   const int32_t userId,
                                   std::unordered_map<std::string, AppFileService::ModuleRemoteFileShare::HmdfsUriInfo>
                                   &uriToDfsUriMaps) override
    {
        return 0;
    }
    int32_t UMountDisShareFile(const std::string &bundleName, const int32_t userId) override { return 0; }
    int32_t GetDfsSwitchStatus(const std::string &networkId, int32_t &switchStatus) override { return 0; }
    int32_t UpdateDfsSwitchStatus(int32_t switchStatus) override { return 0; }
    int32_t GetConnectedDeviceList(std::vector<DfsDeviceInfo> &deviceList) override { return 0; }
    int32_t RegisterFileDfsListener(const std::string &instanceId, const sptr<IFileDfsListener> &listener) override
    {
        return 0;
    }
    int32_t UnregisterFileDfsListener(const std::string &instanceId) override { return 0; }
    int32_t IsSameAccountDevice(const std::string &networkId, bool &isSameAccount) override { return 0; }
};

struct CodeEntry {
    uint32_t code;
    const char *name;
};

static const std::vector<CodeEntry> &GetCodeTable()
{
    static const std::vector<CodeEntry> kTable = {
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_OPEN_P2P_CONNECTION),
         "OPEN_P2P_CONNECTION"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_CLOSE_P2P_CONNECTION),
         "CLOSE_P2P_CONNECTION"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_OPEN_P2P_CONNECTION_EX),
         "OPEN_P2P_CONNECTION_EX"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_CLOSE_P2P_CONNECTION_EX),
         "CLOSE_P2P_CONNECTION_EX"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_PREPARE_SESSION),
         "PREPARE_SESSION"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_CANCEL_COPY_TASK),
         "CANCEL_COPY_TASK"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_CANCEL_INNER_COPY_TASK),
         "CANCEL_INNER_COPY_TASK"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_REQUEST_SEND_FILE),
         "REQUEST_SEND_FILE"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_GET_REMOTE_COPY_INFO),
         "GET_REMOTE_COPY_INFO"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_REGISTER_ASSET_CALLBACK),
         "REGISTER_ASSET_CALLBACK"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_UN_REGISTER_ASSET_CALLBACK),
         "UN_REGISTER_ASSET_CALLBACK"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_PUSH_ASSET),
         "PUSH_ASSET"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::GET_DFS_URI_IS_DIR_FROM_LOCAL),
         "GET_DFS_URI_IS_DIR_FROM_LOCAL"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_UN_MOUNT_DIS_SHARE_FILE),
         "UN_MOUNT_DIS_SHARE_FILE"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_GET_REMOTE_COPY_INFO_ACL),
         "GET_REMOTE_COPY_INFO_ACL"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_REQUEST_SEND_FILE_ACL),
         "REQUEST_SEND_FILE_ACL"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_GET_DFS_SWITCH_STATUS),
         "GET_DFS_SWITCH_STATUS"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_UPDATE_DFS_SWITCH_STATUS),
         "UPDATE_DFS_SWITCH_STATUS"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_GET_CONNECTED_DEVICE_LIST),
         "GET_CONNECTED_DEVICE_LIST"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_REGISTER_FILE_DFS_LISTENER),
         "REGISTER_FILE_DFS_LISTENER"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_UNREGISTER_FILE_DFS_LISTENER),
         "UNREGISTER_FILE_DFS_LISTENER"},
        {static_cast<uint32_t>(DistributedFileDaemonInterfaceCode::DISTRIBUTED_FILE_IS_SAME_ACCOUNT_DEVICE),
         "IS_SAME_ACCOUNT_DEVICE"},
    };
    return kTable;
}

// MODE_ALL_DENIED: IsLocalCalling=true, GetDCallingUid=0, GetCallingAppUid=0, CheckCallerPermission=false
//         Covers: 135-136, 154-155, 258, 291, 340, 379, 454-455, 484-485, 514-515, 556-557,
//                 600-601, 624-625, 643-644
// MODE_SECOND_TIER_DENIED: IsLocalCalling=true, GetDCallingUid=DFS_UID, GetCallingAppUid=DATA_UID, CheckCallerPermission=false
//         Covers: second-tier permission denials 458-459, 488-489, 518-519
// MODE_NON_LOCAL: IsLocalCalling=false → covers 119-120 (E_ALLOW_LOCAL_CALL_ONLY) for non-remote-allowed codes
//         (still calls remote-allowed codes which reach uid denial at 258, 291, 340, 379)
// MODE_SKIP_INTERFACE_TOKEN: Skip interface token → covers line 110 (DFS_DAEMON_DESCRIPTOR_IS_EMPTY)
static void ApplyMode(uint8_t mode)
{
    switch (mode % MODE_COUNT) {
        case MODE_ALL_DENIED:
            g_isLocalCalling = true;
            g_dcallingUid = INVALID_UID;
            g_callingAppUid = INVALID_UID;
            g_checkCallerPermission = false;
            break;
        case MODE_SECOND_TIER_DENIED:
            g_isLocalCalling = true;
            g_dcallingUid = DFS_UID;
            g_callingAppUid = DATA_UID;
            g_checkCallerPermission = false;
            break;
        case MODE_NON_LOCAL:
            g_isLocalCalling = false;
            g_dcallingUid = INVALID_UID;
            g_callingAppUid = INVALID_UID;
            g_checkCallerPermission = false;
            break;
        case MODE_SKIP_INTERFACE_TOKEN:
            g_isLocalCalling = true;
            g_dcallingUid = DFS_UID;
            g_callingAppUid = DATA_UID;
            g_checkCallerPermission = true;
            break;
        default:
            break;
    }
}

void DaemonStubPermissionDeniedFuzzTest(std::shared_ptr<DaemonStub> daemonStubPtr,
                                        const uint8_t *data, size_t size)
{
    if (size < sizeof(uint8_t) + sizeof(uint8_t)) {
        return;
    }
    FuzzedDataProvider provider(data, size);
    uint8_t mode = provider.ConsumeIntegral<uint8_t>();
    uint8_t codeIdx = provider.ConsumeIntegral<uint8_t>();
    std::vector<uint8_t> payload = provider.ConsumeRemainingBytes<uint8_t>();

    ApplyMode(mode);

    const auto &table = GetCodeTable();
    uint32_t code = table[codeIdx % table.size()].code;

    MessageParcel datas;
    MessageParcel reply;
    MessageOption option;

    if (mode % MODE_COUNT == MODE_SKIP_INTERFACE_TOKEN) {
        // Skip interface token intentionally → covers line 110
    } else {
        datas.WriteInterfaceToken(DaemonStub::GetDescriptor());
    }
    if (!payload.empty()) {
        datas.WriteBuffer(payload.data(), payload.size());
    }
    datas.RewindRead(0);

    daemonStubPtr->OnRemoteRequest(code, datas, reply, option);
}
} // namespace OHOS

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    auto daemonStubPtr = std::make_shared<OHOS::DaemonStubImpl>();
    OHOS::DaemonStubPermissionDeniedFuzzTest(daemonStubPtr, data, size);
    return 0;
}
