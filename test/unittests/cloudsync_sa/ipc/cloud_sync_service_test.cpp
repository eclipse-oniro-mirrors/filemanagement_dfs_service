/*
 * Copyright (c) 2023-2025 Huawei Device Co., Ltd.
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

#include <future>
#include <gtest/gtest.h>
#include <initializer_list>
#include <thread>

#include "battersrvclient_mock.h"
#include "cloud_file_kit.h"
#include "cloud_sync_common.h"
#include "cloud_sync_service.h"
#include "dfs_space_report_task.h"
#include "dfsu_access_token_helper_mock.h"
#include "i_cloud_download_callback_mock.h"
#include "os_account_manager_mock.h"
#include "service_callback_mock.h"
#include "system_ability_manager_client_mock.h"
#include "cloud_sync_constants.h"
#include "screen_status.h"
#include "system_mock.h"
#include "ipc_skeleton.h"
#include "accesstoken_kit.h"
#include "accesstoken_kit_mock.h"

namespace OHOS {
pid_t g_uid = 0;
#ifdef CONFIG_IPC_SINGLE
using namespace IPC_SINGLE;
#endif
pid_t IPCSkeleton::GetCallingUid()
{
    return g_uid;
}
namespace FileManagement::CloudSync {

DfsSpaceReportTask::DfsSpaceReportTask(std::shared_ptr<CloudFile::DataSyncManager> dataSyncManager)
    : CycleTask("dfs_space_report_task", {}, ONE_DAY, dataSyncManager)
{
}

int32_t DfsSpaceReportTask::RunTaskForBundle(int32_t userId, std::string bundleName)
{
    return E_OK;
}

namespace Test {
using namespace testing;
using namespace testing::ext;
using namespace std;
using namespace CloudFile;
using namespace OHOS::Security::AccessToken;
using ChargeState = PowerMgr::BatteryChargeState;
using PluggedType = PowerMgr::BatteryPluggedType;
constexpr int32_t SA_ID = 5204;
constexpr int32_t NOTIFY_EVENT_SYNC_TIMEOUT_SECONDS = 5;
constexpr int32_t RESOLVE_EVENT_BUNDLE_NAME_ARG_INDEX = 2;
constexpr int32_t RESOLVE_EVENT_TRACE_ID_ARG_INDEX = 3;

class CloudFileKitMock : public CloudFile::CloudFileKit {
public:
    MOCK_METHOD3(GetCloudUserInfo, int32_t(const std::string &bundleName, const int32_t userId,
                CloudFile::CloudUserInfo &userInfo));
    MOCK_METHOD3(GetAppSwitchStatus, int32_t(const std::string &bundleName, const int32_t userId, bool &switchStatus));
    MOCK_METHOD3(GetAppConfigParams, int32_t(const int32_t userId,
                const std::string &bundleName, std::map<std::string, std::string> &param));
    MOCK_METHOD2(GetCloudAssetsDownloader, std::shared_ptr<CloudAssetsDownloader>(const int32_t userId,
                const std::string &bundleName));
    MOCK_METHOD4(ResolveNotificationEvent, int32_t(const int32_t userId,
                const std::string &extraData, std::string &appBundleName, std::string &prepareTraceId));
};

class NotifyEventDataSyncManagerMock : public CloudFile::DataSyncManager {
public:
    MOCK_METHOD(int32_t, ResetCursor, (const std::string &bundleName, const int32_t &userId, bool flag), (override));
    MOCK_METHOD(int32_t, TriggerStartSync,
                (const std::string &bundleName, int32_t userId, SyncMode type,
                 SyncTriggerType triggerType, std::string prepareTraceId,
                 const std::string &triggerBundleName), (override));
    MOCK_METHOD(int32_t, TryStopSync,
                (const std::string &bundleName, const int32_t userId, bool forceFlag,
                 SyncTriggerType triggerType), (override));
};

class CloudSyncServiceTest : public testing::Test {
public:
    static void SetUpTestCase(void);
    static void TearDownTestCase(void);
    void SetUp();
    void TearDown();
    void VerifyNotifyEventCursorReset(const std::string &extraData, bool resetCursor);
    void VerifyNotifyEventTryStop(const std::string &extraData, bool tryStop);
    static inline std::shared_ptr<SystemAbilityManagerClientMock> saMgrClient_ = nullptr;
    static inline sptr<ISystemAbilityManagerMock> saMgr_ = nullptr;
    static inline shared_ptr<CloudDiskServiceAccessTokenMock> dfsuAccessToken_ = nullptr;
    static inline sptr<CloudSyncService> servicePtr_ = nullptr;
    static inline shared_ptr<BatterySrvClientMock> dfsBatterySrvClient_ = nullptr;
    static inline std::shared_ptr<OsAccountManagerMethodMock> OsAccountMethodMock_ = nullptr;
    static inline std::shared_ptr<SystemMock> sysMock_ = nullptr;
    static inline char validPath1_[PATH_MAX + 1] = {'\0'};
    static inline char validPath2_[PATH_MAX + 1] = {'\0'};
    static inline char invalidPath_[PATH_MAX + 1] = {'\0'};
};

void CloudSyncServiceTest::SetUpTestCase(void)
{
    std::cout << "SetUpTestCase" << std::endl;
    servicePtr_ = sptr(new CloudSyncService(SA_ID));
    saMgr_ = sptr(new ISystemAbilityManagerMock());
    saMgrClient_ = make_shared<SystemAbilityManagerClientMock>();
    ISystemAbilityManagerClient::smc = saMgrClient_;
    servicePtr_->dataSyncManager_ = make_shared<CloudFile::DataSyncManager>();
    dfsBatterySrvClient_ = make_shared<BatterySrvClientMock>();
    BatterySrvClientMock::dfsBatterySrvClient = dfsBatterySrvClient_;
    OsAccountMethodMock_ = make_shared<OsAccountManagerMethodMock>();
    OsAccountManagerMethod::osMethod_ = OsAccountMethodMock_;

    sysMock_ = std::make_shared<SystemMock>();
    SystemMock::EnableMock();
    System::ins = sysMock_;
}

void CloudSyncServiceTest::TearDownTestCase(void)
{
    CloudDiskServiceAccessTokenMock::dfsuAccessToken = nullptr;
    ISystemAbilityManagerClient::smc = nullptr;
    saMgrClient_ = nullptr;
    servicePtr_ = nullptr;
    saMgr_ = nullptr;
    BatterySrvClientMock::dfsBatterySrvClient = nullptr;
    dfsBatterySrvClient_ = nullptr;
    OsAccountMethodMock_ = nullptr;
    OsAccountManagerMethod::osMethod_ = nullptr;

    System::ins = nullptr;
    sysMock_ = nullptr;
    std::cout << "TearDownTestCase" << std::endl;
}

void CloudSyncServiceTest::SetUp(void)
{
    std::cout << "SetUp" << std::endl;
    testing::Mock::VerifyAndClear(dfsuAccessToken_.get());
    dfsuAccessToken_ = make_shared<CloudDiskServiceAccessTokenMock>();
    CloudDiskServiceAccessTokenMock::dfsuAccessToken = dfsuAccessToken_;
}

void CloudSyncServiceTest::TearDown(void)
{
    std::cout << "TearDown" << std::endl;
    dfsuAccessToken_ = nullptr;
}

/**
 * @tc.name: ChangeAppSwitchTest001
 * @tc.desc: Verify the ChangeAppSwitch function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, ChangeAppSwitchTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "ChangeAppSwitchTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string accountId = "";
        bool status = false;
        std::string bundleName = "";

        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));

        int32_t ret = servicePtr_->ChangeAppSwitch(accountId, bundleName, status);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "ChangeAppSwitchTest001 failed";
    }
    GTEST_LOG_(INFO) << "ChangeAppSwitchTest001 end";
}

/**
 * @tc.name: ChangeAppSwitchTest002
 * @tc.desc: Verify the ChangeAppSwitch function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, ChangeAppSwitchTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "ChangeAppSwitchTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string accountId = "";
        bool status = false;
        std::string bundleName = "";

        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(1));
        EXPECT_CALL(*OsAccountMethodMock_, GetOsAccountType(_, _))
            .WillOnce(DoAll(SetArgReferee<1>(AccountSA::OsAccountType::PRIVATE), Return(0)));
        int32_t ret = servicePtr_->ChangeAppSwitch(accountId, bundleName, status);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "ChangeAppSwitchTest002 failed";
    }
    GTEST_LOG_(INFO) << "ChangeAppSwitchTest002 end";
}

/**
 * @tc.name: ChangeAppSwitchTest003
 * @tc.desc: Verify the ChangeAppSwitch function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, ChangeAppSwitchTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "ChangeAppSwitchTest003 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string accountId = "";
        bool status = false;
        std::string bundleName = "";

        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(1));
        EXPECT_CALL(*OsAccountMethodMock_, GetOsAccountType(_, _))
            .WillOnce(DoAll(SetArgReferee<1>(AccountSA::OsAccountType::MAINTENANCE), Return(0)));
        int32_t ret = servicePtr_->ChangeAppSwitch(accountId, bundleName, status);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "ChangeAppSwitchTest003 failed";
    }
    GTEST_LOG_(INFO) << "ChangeAppSwitchTest003 end";
}

/**
 * @tc.name: ChangeAppSwitchTest004
 * @tc.desc: Verify the ChangeAppSwitch function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, ChangeAppSwitchTest004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "ChangeAppSwitchTest004 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string accountId = "";
        bool status = true;
        std::string bundleName = "";

        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));

        int32_t ret = servicePtr_->ChangeAppSwitch(accountId, bundleName, status);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "ChangeAppSwitchTest004 failed";
    }
    GTEST_LOG_(INFO) << "ChangeAppSwitchTest004 end";
}

/**
 * @tc.name:UnRegisterCallbackInnerTest
 * @tc.desc:Verify the UnRegisterCallbackInner function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, UnRegisterCallbackInnerTest, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "UnRegisterCallbackInner Start";
    try {
        std::string callbackId = "";
        std::string bundleName = "";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->UnRegisterCallbackInner(callbackId, bundleName);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "UnRegisterCallbackInner FAILED";
    }
    GTEST_LOG_(INFO) << "UnRegisterCallbackInner End";
}

/**
 * @tc.name:UnRegisterCallbackInnerTest2
 * @tc.desc:Verify the UnRegisterCallbackInner function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, UnRegisterCallbackInnerTest2, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "UnRegisterCallbackInnerTest2 Start";
    try {
        std::string callbackId = "0x0000005a40d3b680";
        std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).Times(2).WillRepeatedly(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).Times(2).WillRepeatedly(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(0));
        EXPECT_CALL(*dfsuAccessToken_, GetPid()).WillOnce(Return(101));
        int ret = servicePtr_->UnRegisterCallbackInner(callbackId, bundleName);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "UnRegisterCallbackInnerTest2 FAILED";
    }
    GTEST_LOG_(INFO) << "UnRegisterCallbackInnerTest2 End";
}

/**
 * @tc.name:UnRegisterCallbackInnerTest3
 * @tc.desc:Verify the UnRegisterCallbackInner function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, UnRegisterCallbackInnerTest3, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "UnRegisterCallbackInnerTest3 Start";
    try {
        std::string callbackId = "0x0000005a40d3b780";
        std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).Times(2).WillRepeatedly(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_))
            .Times(2).WillOnce(Return(E_OK)).WillOnce(Return(E_INVAL_ARG));
        int ret = servicePtr_->UnRegisterCallbackInner(callbackId, bundleName);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "UnRegisterCallbackInnerTest3 FAILED";
    }
    GTEST_LOG_(INFO) << "UnRegisterCallbackInnerTest3 End";
}

/**
 * @tc.name:UnRegisterFileSyncCallbackInnerTest1
 * @tc.desc:Verify the UnRegisterFileSyncCallbackInner function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, UnRegisterFileSyncCallbackInnerTest1, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "UnRegisterFileSyncCallbackInnerTest1 Start";
    try {
        std::string callbackId = "0x0000005a40d3b681";
        std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).Times(2).WillRepeatedly(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(0));
        EXPECT_CALL(*dfsuAccessToken_, GetPid()).WillOnce(Return(101));
        int ret = servicePtr_->UnRegisterFileSyncCallbackInner(callbackId, bundleName);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "UnRegisterFileSyncCallbackInnerTest1 FAILED";
    }
    GTEST_LOG_(INFO) << "UnRegisterFileSyncCallbackInnerTest1 End";
}

/**
 * @tc.name:UnRegisterFileSyncCallbackInnerTest2
 * @tc.desc:Verify the UnRegisterFileSyncCallbackInner function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, UnRegisterFileSyncCallbackInnerTest2, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "UnRegisterFileSyncCallbackInnerTest2 Start";
    try {
        std::string callbackId = "0x0000005a40d3b681";
        std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_))
            .Times(2).WillOnce(Return(E_OK)).WillOnce(Return(E_INVAL_ARG));
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        int ret = servicePtr_->UnRegisterFileSyncCallbackInner(callbackId, bundleName);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "UnRegisterFileSyncCallbackInnerTest2 FAILED";
    }
    GTEST_LOG_(INFO) << "UnRegisterFileSyncCallbackInnerTest2 End";
}

/**
 * @tc.name:RegisterCallbackInnerTest001
 * @tc.desc:Verify the RegisterCallbackInner function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, RegisterCallbackInnerTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RegisterCallbackInner start";
    try {
        std::string callbackId = "";
        std::string bundleName = "";
        sptr<CloudSyncCallbackMock> callback = sptr(new CloudSyncCallbackMock());
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->RegisterCallbackInner(callback, callbackId, bundleName);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "RegisterCallbackInner FAILED";
    }
    GTEST_LOG_(INFO) << "RegisterCallbackInner end";
}

/**
 * @tc.name:RegisterCallbackInnerTest002
 * @tc.desc:Verify the RegisterCallbackInner function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, RegisterCallbackInnerTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RegisterCallbackInner error branch start";
    try {
        std::string callbackId = "0x0000005a40d3b680";
        std::string bundleName = "com.ohos.photos";
        sptr<CloudSyncCallbackMock> callback = nullptr;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->RegisterCallbackInner(callback, callbackId, bundleName);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "RegisterCallbackInner error branch FAILED";
    }
    GTEST_LOG_(INFO) << "RegisterCallbackInner error branch end";
}

/**
 * @tc.name:RegisterCallbackInnerTest003
 * @tc.desc:Verify the RegisterCallbackInner function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, RegisterCallbackInnerTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RegisterCallbackInner branch start";
    try {
        std::string callbackId = "0x0000005a40d3b680";
        std::string bundleName = "com.ohos.photos";
        sptr<CloudSyncCallbackMock> callback = sptr(new CloudSyncCallbackMock());
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).Times(2).WillRepeatedly(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).Times(2).WillRepeatedly(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(0));
        EXPECT_CALL(*dfsuAccessToken_, GetPid()).WillOnce(Return(101));
        int ret = servicePtr_->RegisterCallbackInner(callback, callbackId, bundleName);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "RegisterCallbackInner branch FAILED";
    }
    GTEST_LOG_(INFO) << "RegisterCallbackInner branch end";
}

/**
 * @tc.name:RegisterCallbackInnerTest004
 * @tc.desc:Verify the RegisterCallbackInner function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, RegisterCallbackInnerTest004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RegisterCallbackInnerTest004 branch start";
    try {
        std::string callbackId = "0x0000005a40d3b680";
        std::string bundleName = "com.ohos.photos";
        sptr<CloudSyncCallbackMock> callback = sptr(new CloudSyncCallbackMock());
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).Times(2).WillRepeatedly(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_))
            .Times(2).WillOnce(Return(E_OK)).WillOnce(Return(E_INVAL_ARG));
        int ret = servicePtr_->RegisterCallbackInner(callback, callbackId, bundleName);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "RegisterCallbackInnerTest004 branch FAILED";
    }
    GTEST_LOG_(INFO) << "RegisterCallbackInnerTest004 branch end";
}

/**
 * @tc.name:RegisterFileSyncCallbackInnerTest001
 * @tc.desc:Verify the RegisterFileSyncCallbackInner function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, RegisterFileSyncCallbackInnerTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RegisterFileSyncCallbackInnerTest001 branch start";
    try {
        std::string callbackId = "0x0000005a40d3b680";
        std::string bundleName = "com.ohos.photos";
        sptr<CloudSyncCallbackMock> callback = sptr(new CloudSyncCallbackMock());
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).Times(2).WillRepeatedly(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(0));
        EXPECT_CALL(*dfsuAccessToken_, GetPid()).WillOnce(Return(101));
        int ret = servicePtr_->RegisterFileSyncCallbackInner(callback, callbackId, bundleName);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "RegisterFileSyncCallbackInnerTest001 branch FAILED";
    }
    GTEST_LOG_(INFO) << "RegisterFileSyncCallbackInnerTest001 branch end";
}

/**
 * @tc.name:RegisterFileSyncCallbackInnerTest002
 * @tc.desc:Verify the RegisterFileSyncCallbackInner function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, RegisterFileSyncCallbackInnerTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RegisterFileSyncCallbackInnerTest002 branch start";
    try {
        std::string callbackId = "0x0000005a40d3b680";
        std::string bundleName = "com.ohos.photos";
        sptr<CloudSyncCallbackMock> callback = sptr(new CloudSyncCallbackMock());
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_))
            .Times(2).WillOnce(Return(E_OK)).WillOnce(Return(E_INVAL_ARG));
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        int ret = servicePtr_->RegisterFileSyncCallbackInner(callback, callbackId, bundleName);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "RegisterFileSyncCallbackInnerTest002 branch FAILED";
    }
    GTEST_LOG_(INFO) << "RegisterFileSyncCallbackInnerTest002 branch end";
}

/**
 * @tc.name:RegisterCheckTriggerCallbackInnerTest001
 * @tc.desc:Verify RegisterCheckTriggerCallbackInner returns E_PERMISSION_DENIED when permission is denied.
 * @tc.type:FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, RegisterCheckTriggerCallbackInnerTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest001 start";
    try {
        std::string callbackId = "0x0000005a40d3b681";
        std::string bundleName = "com.ohos.photos";
        sptr<CheckTriggerCallbackMock> callback = sptr(new CheckTriggerCallbackMock());
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->RegisterCheckTriggerCallbackInner(callback, callbackId, bundleName);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest001 FAILED";
    }
    GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest001 end";
}

/**
 * @tc.name:RegisterCheckTriggerCallbackInnerTest002
 * @tc.desc:Verify RegisterCheckTriggerCallbackInner rejects a null remote object.
 * @tc.type:FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, RegisterCheckTriggerCallbackInnerTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest002 start";
    try {
        std::string callbackId = "0x0000005a40d3b681";
        std::string bundleName = "com.ohos.photos";
        sptr<CheckTriggerCallbackMock> callback = nullptr;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        int ret = servicePtr_->RegisterCheckTriggerCallbackInner(callback, callbackId, bundleName);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest002 FAILED";
    }
    GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest002 end";
}

/**
 * @tc.name:RegisterCheckTriggerCallbackInnerTest003
 * @tc.desc:Verify RegisterCheckTriggerCallbackInner succeeds with valid callback and permissions.
 * @tc.type:FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, RegisterCheckTriggerCallbackInnerTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest003 start";
    try {
        std::string callbackId = "0x0000005a40d3b681";
        std::string bundleName = "com.ohos.photos";
        sptr<CheckTriggerCallbackMock> callback = sptr(new CheckTriggerCallbackMock());
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).Times(2).WillRepeatedly(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        int ret = servicePtr_->RegisterCheckTriggerCallbackInner(callback, callbackId, bundleName);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest003 FAILED";
    }
    GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest003 end";
}

/**
 * @tc.name:RegisterCheckTriggerCallbackInnerTest004
 * @tc.desc:Verify RegisterCheckTriggerCallbackInner returns error when target bundle name resolution fails.
 * @tc.type:FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, RegisterCheckTriggerCallbackInnerTest004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest004 start";
    try {
        std::string callbackId = "0x0000005a40d3b681";
        std::string bundleName = "com.ohos.photos";
        sptr<CheckTriggerCallbackMock> callback = sptr(new CheckTriggerCallbackMock());
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_INVAL_ARG));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).Times(0);
        int ret = servicePtr_->RegisterCheckTriggerCallbackInner(callback, callbackId, bundleName);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest004 FAILED";
    }
    GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest004 end";
}

/**
 * @tc.name:RegisterCheckTriggerCallbackInnerTest005
 * @tc.desc:Verify RegisterCheckTriggerCallbackInner returns error when bundle user info resolution fails.
 * @tc.type:FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, RegisterCheckTriggerCallbackInnerTest005, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest005 start";
    try {
        std::string callbackId = "0x0000005a40d3b681";
        std::string bundleName = "com.ohos.photos";
        sptr<CheckTriggerCallbackMock> callback = sptr(new CheckTriggerCallbackMock());
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_))
            .WillOnce(DoAll(SetArgReferee<0>(bundleName), Return(E_OK)))
            .WillOnce(Return(E_INVAL_ARG));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).Times(0);
        int ret = servicePtr_->RegisterCheckTriggerCallbackInner(callback, callbackId, bundleName);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest005 FAILED";
    }
    GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest005 end";
}

/**
 * @tc.name:RegisterCheckTriggerCallbackInnerTest006
 * @tc.desc:Verify RegisterCheckTriggerCallbackInner returns E_PERMISSION_SYSTEM when caller is not a system app.
 * @tc.type:FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, RegisterCheckTriggerCallbackInnerTest006, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest006 start";
    try {
        std::string callbackId = "0x0000005a40d3b681";
        std::string bundleName = "com.ohos.photos";
        sptr<CheckTriggerCallbackMock> callback = sptr(new CheckTriggerCallbackMock());
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(false));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).Times(0);
        int ret = servicePtr_->RegisterCheckTriggerCallbackInner(callback, callbackId, bundleName);
        EXPECT_EQ(ret, E_PERMISSION_SYSTEM);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest006 FAILED";
    }
    GTEST_LOG_(INFO) << "RegisterCheckTriggerCallbackInnerTest006 end";
}

/**
 * @tc.name:UnRegisterCheckTriggerCallbackInnerTest001
 * @tc.desc:Verify UnRegisterCheckTriggerCallbackInner succeeds with valid permissions.
 * @tc.type:FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, UnRegisterCheckTriggerCallbackInnerTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "UnRegisterCheckTriggerCallbackInnerTest001 start";
    try {
        std::string callbackId = "0x0000005a40d3b681";
        std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).Times(2).WillRepeatedly(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        int ret = servicePtr_->UnRegisterCheckTriggerCallbackInner(callbackId, bundleName);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "UnRegisterCheckTriggerCallbackInnerTest001 FAILED";
    }
    GTEST_LOG_(INFO) << "UnRegisterCheckTriggerCallbackInnerTest001 end";
}

/**
 * @tc.name:UnRegisterCheckTriggerCallbackInnerTest002
 * @tc.desc:Verify UnRegisterCheckTriggerCallbackInner returns E_PERMISSION_DENIED when permission is denied.
 * @tc.type:FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, UnRegisterCheckTriggerCallbackInnerTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "UnRegisterCheckTriggerCallbackInnerTest002 start";
    try {
        std::string callbackId = "0x0000005a40d3b681";
        std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int32_t ret = servicePtr_->UnRegisterCheckTriggerCallbackInner(callbackId, bundleName);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "UnRegisterCheckTriggerCallbackInnerTest002 FAILED";
    }
    GTEST_LOG_(INFO) << "UnRegisterCheckTriggerCallbackInnerTest002 end";
}

/**
 * @tc.name:UnRegisterCheckTriggerCallbackInnerTest003
 * @tc.desc:Verify UnRegisterCheckTriggerCallbackInner returns error when target bundle name resolution fails.
 * @tc.type:FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, UnRegisterCheckTriggerCallbackInnerTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "UnRegisterCheckTriggerCallbackInnerTest003 start";
    try {
        std::string callbackId = "0x0000005a40d3b681";
        std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_INVAL_ARG));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).Times(0);
        int32_t ret = servicePtr_->UnRegisterCheckTriggerCallbackInner(callbackId, bundleName);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "UnRegisterCheckTriggerCallbackInnerTest003 FAILED";
    }
    GTEST_LOG_(INFO) << "UnRegisterCheckTriggerCallbackInnerTest003 end";
}

/**
 * @tc.name:UnRegisterCheckTriggerCallbackInnerTest004
 * @tc.desc:Verify UnRegisterCheckTriggerCallbackInner returns error when bundle user info resolution fails.
 * @tc.type:FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, UnRegisterCheckTriggerCallbackInnerTest004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "UnRegisterCheckTriggerCallbackInnerTest004 start";
    try {
        std::string callbackId = "0x0000005a40d3b681";
        std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_))
            .WillOnce(DoAll(SetArgReferee<0>(bundleName), Return(E_OK)))
            .WillOnce(Return(E_INVAL_ARG));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).Times(0);
        int32_t ret = servicePtr_->UnRegisterCheckTriggerCallbackInner(callbackId, bundleName);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "UnRegisterCheckTriggerCallbackInnerTest004 FAILED";
    }
    GTEST_LOG_(INFO) << "UnRegisterCheckTriggerCallbackInnerTest004 end";
}

/**
 * @tc.name:UnRegisterCheckTriggerCallbackInnerTest005
 * @tc.desc:Verify UnRegisterCheckTriggerCallbackInner returns E_PERMISSION_SYSTEM when caller is not a system app.
 * @tc.type:FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, UnRegisterCheckTriggerCallbackInnerTest005, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "UnRegisterCheckTriggerCallbackInnerTest005 start";
    try {
        std::string callbackId = "0x0000005a40d3b681";
        std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(false));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).Times(0);
        int32_t ret = servicePtr_->UnRegisterCheckTriggerCallbackInner(callbackId, bundleName);
        EXPECT_EQ(ret, E_PERMISSION_SYSTEM);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "UnRegisterCheckTriggerCallbackInnerTest005 FAILED";
    }
    GTEST_LOG_(INFO) << "UnRegisterCheckTriggerCallbackInnerTest005 end";
}

/**
 * @tc.name:TriggerSyncInnerTest
 * @tc.desc:Verify the TriggerSyncInner function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, TriggerSyncInnerTest, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerSyncInner start";
    try {
        std::string bundleName = "com.ohos.photos";
        int32_t userId = 0;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->TriggerSyncInner(bundleName, userId);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerSyncInner FAILED";
    }
    GTEST_LOG_(INFO) << "TriggerSyncInner end";
}

/**
 * @tc.name:StopSyncInnerTest
 * @tc.desc:Verify the StopSyncInner function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, StopSyncInnerTest, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StopSyncInner Start";
    try {
        std::string bundleName = "";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->StopSyncInner(bundleName);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StopSyncInner FAILED";
    }
    GTEST_LOG_(INFO) << "StopSyncInner End";
}

/**
 * @tc.name:CleanCacheInnerTest
 * @tc.desc:Verify the CleanCacheInner function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, CleanCacheInnerTest, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "CleanCacheInner Start";
    try {
        std::string uri = "";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->CleanCacheInner(uri);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "CleanCacheInner FAILED";
    }
    GTEST_LOG_(INFO) << "CleanCacheInner End";
}

/**
 * @tc.name: CleanCacheInnerWithBundleNameTest001
 * @tc.desc: Verify the CleanAllFileCacheInner function with bundleName parameter.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, CleanCacheInnerWithBundleNameTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(-1));

        int32_t ret = servicePtr_->CleanAllFileCacheInner(bundleName);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest001 failed";
    }
    GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest001 end";
}

/**
 * @tc.name: CleanCacheInnerWithBundleNameTest002
 * @tc.desc: Verify the CleanAllFileCacheInner function with bundleName parameter and permission granted.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, CleanCacheInnerWithBundleNameTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string bundleName = "com.ohos.photos";
        
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));
        int32_t ret = servicePtr_->CleanAllFileCacheInner(bundleName);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest002 failed";
    }
    GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest002 end";
}

/**
 * @tc.name: CleanCacheInnerWithBundleNameTest003
 * @tc.desc: Verify the CleanAllFileCacheInner function with bundleName parameter and userId invalid.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, CleanCacheInnerWithBundleNameTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest003 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string bundleName = "com.ohos.photos";
        
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(-1));
        int32_t ret = servicePtr_->CleanAllFileCacheInner(bundleName);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest003 failed";
    }
    GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest003 end";
}

/**
 * @tc.name: CleanCacheInnerWithBundleNameTest004
 * @tc.desc: Verify the CleanAllFileCacheInner function with bundleName parameter.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, CleanCacheInnerWithBundleNameTest004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        
        int32_t ret = servicePtr_->CleanAllFileCacheInner();
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest004 failed";
    }
    GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest004 end";
}

/**
 * @tc.name: CleanCacheInnerWithBundleNameTest005
 * @tc.desc: Verify the CleanAllFileCacheInner function with bundleName parameter and permission granted.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, CleanCacheInnerWithBundleNameTest005, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest005 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string bundleName = "com.ohos.photos";
        
        int32_t ret = servicePtr_->CleanAllFileCacheInner();
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest005 failed";
    }
    GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest005 end";
}

/**
 * @tc.name: GetCachedTotalSizeInnerTest001
 * @tc.desc: Verify the GetCachedTotalSizeInner function with permission denied.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, GetCachedTotalSizeInnerTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string bundleName = "com.ohos.photos";
        int64_t totalSize = 0;
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(-1));

        int32_t ret = servicePtr_->GetCachedTotalSizeInner(bundleName, totalSize);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest001 failed";
    }
    GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest001 end";
}

/**
 * @tc.name: GetCachedTotalSizeInnerTest002
 * @tc.desc: Verify the GetCachedTotalSizeInner function with permission granted.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, GetCachedTotalSizeInnerTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string bundleName = "com.ohos.photos";
        int64_t totalSize = 0;
        
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));
        int32_t ret = servicePtr_->GetCachedTotalSizeInner(bundleName, totalSize);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest002 failed";
    }
    GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest002 end";
}

/**
 * @tc.name: GetCachedTotalSizeInnerTest003
 * @tc.desc: Verify the GetCachedTotalSizeInner function with userId invalid.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, GetCachedTotalSizeInnerTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest003 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string bundleName = "com.ohos.photos";
        int64_t totalSize = 0;
        
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(-1));
        int32_t ret = servicePtr_->GetCachedTotalSizeInner(bundleName, totalSize);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest003 failed";
    }
    GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest003 end";
}

/**
 * @tc.name: GetCachedTotalSizeInnerTest004
 * @tc.desc: Verify the GetCachedTotalSizeInner function with permission denied.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, GetCachedTotalSizeInnerTest004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest004 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        int64_t totalSize = 0;
        
        int32_t ret = servicePtr_->GetCachedTotalSizeInner(totalSize);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest004 failed";
    }
    GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest004 end";
}

/**
 * @tc.name: GetCachedTotalSizeInnerTest006
 * @tc.desc: Verify the GetCachedTotalSizeInner function with userId invalid.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, GetCachedTotalSizeInnerTest006, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest006 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        int64_t totalSize = 0;
        
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(false));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(1));
        int32_t ret = servicePtr_->GetCachedTotalSizeInner(totalSize);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest006 failed";
    }
    GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest006 end";
}

/**
 * @tc.name: GetCachedTotalSizeInnerTest007
 * @tc.desc: Verify the GetCachedTotalSizeInner function with userId invalid.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, GetCachedTotalSizeInnerTest007, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest007 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        int64_t totalSize = 0;
        
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_INVAL_ARG));
        int32_t ret = servicePtr_->GetCachedTotalSizeInner(totalSize);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest007 failed";
    }
    GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest007 end";
}

/**
 * @tc.name: CleanCacheInnerWithBundleNameTest006
 * @tc.desc: Verify the CleanAllFileCacheInner function with bundleName parameter and permission granted.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, CleanCacheInnerWithBundleNameTest006, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest006 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string bundleName = "com.ohos.photos";
        
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_INVAL_ARG));
        int32_t ret = servicePtr_->CleanAllFileCacheInner();
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest006 failed";
    }
    GTEST_LOG_(INFO) << "CleanCacheInnerWithBundleNameTest006 end";
}

/**
 * @tc.name: GetCachedTotalSizeInnerTest008
 * @tc.desc: Verify the GetCachedTotalSizeInner function with userId invalid.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, GetCachedTotalSizeInnerTest008, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest008 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        int64_t totalSize = 0;
        
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));
        int32_t ret = servicePtr_->GetCachedTotalSizeInner(totalSize);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest008 failed";
    }
    GTEST_LOG_(INFO) << "GetCachedTotalSizeInnerTest008 end";
}

/**
 * @tc.name:EnableCloudTest
 * @tc.desc:Verify the EnableCloud function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, EnableCloudTest, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "EnableCloud start";
    try {
        std::string accountId = "testId";
        SwitchDataObj switchData;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->EnableCloud(accountId, switchData);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "EnableCloud FAILED";
    }
    GTEST_LOG_(INFO) << "EnableCloud end";
}

/**
 * @tc.name:CleanTest
 * @tc.desc:Verify the Clean function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, CleanTest, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "DisableCloud start";
    try {
        std::string accountId = "testId";
        CleanOptions cleanOptions;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->Clean(accountId, cleanOptions);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "Clean FAILED";
    }
    GTEST_LOG_(INFO) << "Clean end";
}


/**
 * @tc.name:StopDownloadFileTest002
 * @tc.desc:Verify the StopDownloadFile function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, StopDownloadFileTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StopDownloadFile start";
    try {
        int64_t downloadId = 0;
        bool needClean = false;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(0));
        EXPECT_CALL(*dfsuAccessToken_, GetPid()).WillOnce(Return(101));
        int ret = servicePtr_->StopDownloadFile(downloadId, needClean);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StopDownloadFileTest002 FAILED";
    }
    GTEST_LOG_(INFO) << "StopDownloadFileTest002 end";
}

/**
 * @tc.name:StopDownloadFileTest
 * @tc.desc:Verify the StopDownloadFile function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, StopDownloadFileTest, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StopDownloadFile start";
    try {
        int64_t downloadId = 0;
        bool needClean = false;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->StopDownloadFile(downloadId, needClean);
        EXPECT_EQ(E_PERMISSION_DENIED, ret);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StopDownloadFile FAILED";
    }
    GTEST_LOG_(INFO) << "StopDownloadFile end";
}

/**
 * @tc.name:UploadAssetTest
 * @tc.desc:Verify the UploadAsset function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, UploadAssetTest, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "UploadAsset start";
    try {
        int32_t userId = 100;
        std::string request = "testReq";
        std::string result = "expRes";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->UploadAsset(userId, request, result);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "UploadAsset FAILED";
    }
    GTEST_LOG_(INFO) << "UploadAsset end";
}

/**
 * @tc.name:DownloadFileTest001
 * @tc.desc:Verify the DownloadFile function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, DownloadFileTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "DownloadFileTest001 start";
    try {
        int32_t userId = 100;
        std::string bundleName = "com.ohos.photos";
        std::string uri = "file://com.hmos.notepad/data/storage/el2/distributedfiles/dir/1.txt";
        AssetInfoObj assetInfoObj;
        assetInfoObj.uri = uri;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->DownloadFile(userId, bundleName, assetInfoObj);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "DownloadFileTest001 FAILED";
    }
    GTEST_LOG_(INFO) << "DownloadFileTest001 end";
}

/**
 * @tc.name:DownloadAssetTest001
 * @tc.desc:Verify the DownloadAsset function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, DownloadAssetTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "DownloadAssetTest001 start";
    try {
        uint64_t taskId = 100;
        int32_t userId = 100;
        std::string bundleName = "com.ohos.photos";
        std::string networkId = "0.0.0.0";
        std::string uri = "file://com.hmos.notepad/data/storage/el2/distributedfiles/dir/1.txt";
        AssetInfoObj assetInfoObj;
        assetInfoObj.uri = uri;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->DownloadAsset(taskId, userId, bundleName, networkId, assetInfoObj);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "DownloadAssetTest001 FAILED";
    }
    GTEST_LOG_(INFO) << "DownloadAssetTest001 end";
}

/**
 * @tc.name:DownloadAssetTest002
 * @tc.desc:Verify the DownloadAsset function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, DownloadAssetTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "DownloadAssetTest002 start";
    try {
        uint64_t taskId = 100;
        int32_t userId = 100;
        std::string bundleName = "com.ohos.photos";
        std::string networkId = "edge2cloud";
        AssetInfoObj assetInfoObj;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->DownloadAsset(taskId, userId, bundleName, networkId, assetInfoObj);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "DownloadAssetTest002 FAILED";
    }
    GTEST_LOG_(INFO) << "DownloadAssetTest002 end";
}

/**
 * @tc.name:RegisterDownloadAssetCallbackTest
 * @tc.desc:Verify the RegisterDownloadAssetCallback function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, RegisterDownloadAssetCallbackTest, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RegisterDownloadAssetCallback start";
    try {
        sptr<CloudSyncCallbackMock> callback = sptr(new CloudSyncCallbackMock());
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->RegisterDownloadAssetCallback(callback);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "RegisterDownloadAssetCallback FAILED";
    }
    GTEST_LOG_(INFO) << "RegisterDownloadAssetCallback end";
}

/**
 * @tc.name:RegisterDownloadAssetCallbackTest002
 * @tc.desc:Verify theRegisterDownloadAssetCallback function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, RegisterDownloadAssetCallbackTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RegisterDownloadAssetCallback error branch start";
    try {
        sptr<CloudSyncCallbackMock> callback = nullptr;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->RegisterDownloadAssetCallback(callback);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "RegisterDownloadAssetCallback error branch FAILED";
    }
    GTEST_LOG_(INFO) << "RegisterDownloadAssetCallback error branch end";
}

/**
 * @tc.name:DeleteAssetTest001
 * @tc.desc:Verify the DeleteAsset function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, DeleteAssetTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "DeleteAssetTest001 start";
    try {
        int32_t userId = 100;
        std::string uri = "";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->DeleteAsset(userId, uri);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "DeleteAssetTest001 FAILED";
    }
    GTEST_LOG_(INFO) << "DeleteAssetTest001 end";
}

/**
 * @tc.name:DeleteAssetTest002
 * @tc.desc:Verify the DeleteAsset function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, DeleteAssetTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "DeleteAssetTest002 start";
    try {
        int32_t userId = 100;
        std::string uri = "file://com.hmos.notepad/data/storage/el2/distributedfiles/dir/1.txt";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int ret = servicePtr_->DeleteAsset(userId, uri);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "DeleteAssetTest002 FAILED";
    }
    GTEST_LOG_(INFO) << "DeleteAssetTest002 end";
}

/**
 * @tc.name:GetHmdfsPathTest001
 * @tc.desc:Verify the GetHmdfsPath function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, GetHmdfsPathTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetHmdfsPathTest001 start";
    try {
        std::string uri = "";
        int32_t userId = 100;
        std::string ret = servicePtr_->GetHmdfsPath(uri, userId);
        EXPECT_EQ(ret, "");
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "GetHmdfsPathTest001 FAILED";
    }
    GTEST_LOG_(INFO) << "GetHmdfsPathTest001 end";
}

/**
 * @tc.name:GetHmdfsPathTest002
 * @tc.desc:Verify the GetHmdfsPath function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, GetHmdfsPathTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetHmdfsPathTest002 start";
    try {
        std::string uri = "invaild_uri";
        int32_t userId = 100;
        std::string ret = servicePtr_->GetHmdfsPath(uri, userId);
        EXPECT_EQ(ret, "");
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "GetHmdfsPathTest002 FAILED";
    }
    GTEST_LOG_(INFO) << "GetHmdfsPathTest002 end";
}

/**
 * @tc.name:GetHmdfsPathTest003
 * @tc.desc:Verify the GetHmdfsPath function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, GetHmdfsPathTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetHmdfsPathTest003 start";
    try {
        std::string uri = "file://com.hmos.notepad/data/storage/el2/distributedfiles/dir/1...txt";
        int32_t userId = 100;
        std::string ret = servicePtr_->GetHmdfsPath(uri, userId);
        std::string out = "/mnt/hmdfs/100/account/device_view/local/data/com.hmos.notepad/dir/1...txt";
        EXPECT_EQ(ret, out);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "GetHmdfsPathTest003 FAILED";
    }
    GTEST_LOG_(INFO) << "GetHmdfsPathTest003 end";
}

/**
 * @tc.name:GetHmdfsPathTest004
 * @tc.desc:Verify the GetHmdfsPath function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, GetHmdfsPathTest004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetHmdfsPathTest004 start";
    try {
        std::string uri = "file://com.hmos.notepad/data/storage/el2/distributedfiles/../../dir/1.txt";
        int32_t userId = 100;
        std::string ret = servicePtr_->GetHmdfsPath(uri, userId);
        EXPECT_EQ(ret, "");
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "GetHmdfsPathTest004 FAILED";
    }
    GTEST_LOG_(INFO) << "GetHmdfsPathTest004 end";
}

/**
 * @tc.name:GetHmdfsPathTest005
 * @tc.desc:Verify the GetHmdfsPath function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, GetHmdfsPathTest005, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetHmdfsPathTest005 start";
    try {
        std::string uri = "file://./data/storage/el2/distributedfiles/dir/1.txt";
        int32_t userId = 100;
        std::string ret = servicePtr_->GetHmdfsPath(uri, userId);
        EXPECT_EQ(ret, "");
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "GetHmdfsPathTest005 FAILED";
    }
    GTEST_LOG_(INFO) << "GetHmdfsPathTest005 end";
}

/**
 * @tc.name:GetHmdfsPathTest006
 * @tc.desc:Verify the GetHmdfsPath function.
 * @tc.type:FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, GetHmdfsPathTest006, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetHmdfsPathTest006 start";
    try {
        std::string uri = "file:///data/storage/el2/distributedfiles/dir/1.txt";
        int32_t userId = 100;
        std::string ret = servicePtr_->GetHmdfsPath(uri, userId);
        EXPECT_EQ(ret, "");
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "GetHmdfsPathTest006 FAILED";
    }
    GTEST_LOG_(INFO) << "GetHmdfsPathTest006 end";
}

/**
 * @tc.name: OnStopTest001
 * @tc.desc: Verify the OnStop function.
 * @tc.type: FUNC
 */
HWTEST_F(CloudSyncServiceTest, OnStopTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "OnStopTest001 start";
    try {
        EXPECT_CALL(*saMgrClient_, GetSystemAbilityManager()).WillRepeatedly(Return(nullptr));
        servicePtr_->batteryStatusListener_ = nullptr;
        servicePtr_->screenStatusListener_ = nullptr;
        servicePtr_->userStatusListener_ = nullptr;
        servicePtr_->OnStop();
        EXPECT_EQ(servicePtr_->batteryStatusListener_, nullptr);
        EXPECT_EQ(servicePtr_->screenStatusListener_, nullptr);
        EXPECT_EQ(servicePtr_->userStatusListener_, nullptr);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "OnStopTest001 FAILED";
    }
    GTEST_LOG_(INFO) << "OnStopTest001 end";
}

/**
 * @tc.name: OnStopTest002
 * @tc.desc: Verify the OnStop function.
 * @tc.type: FUNC
 */
HWTEST_F(CloudSyncServiceTest, OnStopTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "OnStopTest002 start";
    try {
        EXPECT_CALL(*saMgrClient_, GetSystemAbilityManager()).WillRepeatedly(Return(nullptr));
        servicePtr_->batteryStatusListener_ = make_shared<BatteryStatusListener>(nullptr);
        servicePtr_->screenStatusListener_ = make_shared<ScreenStatusListener>(nullptr);
        servicePtr_->userStatusListener_ = make_shared<UserStatusListener>(nullptr);
        servicePtr_->OnStop();
        EXPECT_EQ(servicePtr_->batteryStatusListener_, nullptr);
        EXPECT_EQ(servicePtr_->screenStatusListener_, nullptr);
        EXPECT_EQ(servicePtr_->userStatusListener_, nullptr);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "OnStopTest002 FAILED";
    }
    GTEST_LOG_(INFO) << "OnStopTest002 end";
}

/**
 * @tc.name: OnStopTest003
 * @tc.desc: Verify the OnStop function.
 * @tc.type: FUNC
 */
HWTEST_F(CloudSyncServiceTest, OnStopTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "OnStopTest003 start";
    try {
        EXPECT_CALL(*saMgrClient_, GetSystemAbilityManager()).WillRepeatedly(Return(nullptr));
        servicePtr_->batteryStatusListener_ = nullptr;
        servicePtr_->screenStatusListener_ = make_shared<ScreenStatusListener>(nullptr);
        servicePtr_->userStatusListener_ = make_shared<UserStatusListener>(nullptr);
        servicePtr_->OnStop();
        EXPECT_EQ(servicePtr_->batteryStatusListener_, nullptr);
        EXPECT_EQ(servicePtr_->screenStatusListener_, nullptr);
        EXPECT_EQ(servicePtr_->userStatusListener_, nullptr);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "OnStopTest003 FAILED";
    }
    GTEST_LOG_(INFO) << "OnStopTest003 end";
}

/**
 * @tc.name: OnStopTest004
 * @tc.desc: Verify the OnStop function.
 * @tc.type: FUNC
 */
HWTEST_F(CloudSyncServiceTest, OnStopTest004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "OnStopTest004 start";
    try {
        EXPECT_CALL(*saMgrClient_, GetSystemAbilityManager()).WillRepeatedly(Return(nullptr));
        servicePtr_->batteryStatusListener_ = make_shared<BatteryStatusListener>(nullptr);
        servicePtr_->screenStatusListener_ = nullptr;
        servicePtr_->userStatusListener_ = make_shared<UserStatusListener>(nullptr);
        servicePtr_->OnStop();
        EXPECT_EQ(servicePtr_->batteryStatusListener_, nullptr);
        EXPECT_EQ(servicePtr_->screenStatusListener_, nullptr);
        EXPECT_EQ(servicePtr_->userStatusListener_, nullptr);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "OnStopTest004 FAILED";
    }
    GTEST_LOG_(INFO) << "OnStopTest004 end";
}

/**
 * @tc.name: OnStopTest005
 * @tc.desc: Verify the OnStop function.
 * @tc.type: FUNC
 */
HWTEST_F(CloudSyncServiceTest, OnStopTest005, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "OnStopTest005 start";
    try {
        EXPECT_CALL(*saMgrClient_, GetSystemAbilityManager()).WillRepeatedly(Return(nullptr));
        servicePtr_->batteryStatusListener_ = make_shared<BatteryStatusListener>(nullptr);
        servicePtr_->screenStatusListener_ = make_shared<ScreenStatusListener>(nullptr);
        servicePtr_->userStatusListener_ = nullptr;
        servicePtr_->OnStop();
        EXPECT_EQ(servicePtr_->batteryStatusListener_, nullptr);
        EXPECT_EQ(servicePtr_->screenStatusListener_, nullptr);
        EXPECT_EQ(servicePtr_->userStatusListener_, nullptr);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "OnStopTest005 FAILED";
    }
    GTEST_LOG_(INFO) << "OnStopTest005 end";
}

/**
 * @tc.name: OnStopTest006
 * @tc.desc: Verify the OnStop function.
 * @tc.type: FUNC
 */
HWTEST_F(CloudSyncServiceTest, OnStopTest006, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "OnStopTest006 start";
    try {
        EXPECT_CALL(*saMgrClient_, GetSystemAbilityManager()).WillRepeatedly(Return(nullptr));
        servicePtr_->batteryStatusListener_ = make_shared<BatteryStatusListener>(nullptr);
        servicePtr_->screenStatusListener_ = nullptr;
        servicePtr_->userStatusListener_ = nullptr;
        servicePtr_->OnStop();
        EXPECT_EQ(servicePtr_->batteryStatusListener_, nullptr);
        EXPECT_EQ(servicePtr_->screenStatusListener_, nullptr);
        EXPECT_EQ(servicePtr_->userStatusListener_, nullptr);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "OnStopTest006 FAILED";
    }
    GTEST_LOG_(INFO) << "OnStopTest006 end";
}

/**
 * @tc.name: OnStopTest007
 * @tc.desc: Verify the OnStop function.
 * @tc.type: FUNC
 */
HWTEST_F(CloudSyncServiceTest, OnStopTest007, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "OnStopTest007 start";
    try {
        EXPECT_CALL(*saMgrClient_, GetSystemAbilityManager()).WillRepeatedly(Return(nullptr));
        servicePtr_->batteryStatusListener_ = nullptr;
        servicePtr_->screenStatusListener_ = make_shared<ScreenStatusListener>(nullptr);
        servicePtr_->userStatusListener_ = nullptr;
        servicePtr_->OnStop();
        EXPECT_EQ(servicePtr_->batteryStatusListener_, nullptr);
        EXPECT_EQ(servicePtr_->screenStatusListener_, nullptr);
        EXPECT_EQ(servicePtr_->userStatusListener_, nullptr);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "OnStopTest007 FAILED";
    }
    GTEST_LOG_(INFO) << "OnStopTest007 end";
}

/**
 * @tc.name: OnStopTest008
 * @tc.desc: Verify the OnStop function.
 * @tc.type: FUNC
 */
HWTEST_F(CloudSyncServiceTest, OnStopTest008, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "OnStopTest008 start";
    try {
        EXPECT_CALL(*saMgrClient_, GetSystemAbilityManager()).WillRepeatedly(Return(nullptr));
        servicePtr_->batteryStatusListener_ = nullptr;
        servicePtr_->screenStatusListener_ = nullptr;
        servicePtr_->userStatusListener_ = make_shared<UserStatusListener>(nullptr);
        servicePtr_->OnStop();
        EXPECT_EQ(servicePtr_->batteryStatusListener_, nullptr);
        EXPECT_EQ(servicePtr_->screenStatusListener_, nullptr);
        EXPECT_EQ(servicePtr_->userStatusListener_, nullptr);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "OnStopTest008 FAILED";
    }
    GTEST_LOG_(INFO) << "OnStopTest008 end";
}

/**
 * @tc.name: OnAddSystemAbilityTest
 * @tc.desc: Verify the OnAddSystemAbility function.
 * @tc.type: FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, OnAddSystemAbilityTest, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "OnAddSystemAbility start";
    try {
        int32_t systemAbilityId = 100;
        std::string deviceId = "";
        servicePtr_->OnAddSystemAbility(systemAbilityId, deviceId);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "OnAddSystemAbility FAILED";
    }
    GTEST_LOG_(INFO) << "OnAddSystemAbility end";
}

/**
 * @tc.name: OnAddSystemAbilityTest002
 * @tc.desc: Verify the OnAddSystemAbility function.
 * @tc.type: FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, OnAddSystemAbilityTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "OnAddSystemAbilityTest002 start";
    try {
        int32_t systemAbilityId = 1909;
        std::string deviceId = "";
        EXPECT_CALL(*saMgrClient_, GetSystemAbilityManager()).WillRepeatedly(Return(nullptr));
        servicePtr_->OnAddSystemAbility(systemAbilityId, deviceId);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "OnAddSystemAbilityTest002 FAILED";
    }
    GTEST_LOG_(INFO) << "OnAddSystemAbilityTest002 end";
}

/**
 * @tc.name: LoadRemoteSATest001
 * @tc.desc: Verify the LoadRemoteSA function.
 * @tc.type: FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, LoadRemoteSATest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "LoadRemoteSATest001 start";
    try {
        std::string deviceId = "";
        int ret = servicePtr_->LoadRemoteSA(deviceId);
        EXPECT_EQ(ret, E_SA_LOAD_FAILED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "LoadRemoteSATest001 FAILED";
    }
    GTEST_LOG_(INFO) << "LoadRemoteSATest001 end";
}

/**
 * @tc.name: LoadRemoteSATest002
 * @tc.desc: Verify the LoadRemoteSA function.
 * @tc.type: FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, LoadRemoteSATest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "LoadRemoteSATest002 start";
    try {
        std::string deviceId = "abc123";
        EXPECT_CALL(*saMgrClient_, GetSystemAbilityManager()).WillOnce(Return(nullptr));
        int ret = servicePtr_->LoadRemoteSA(deviceId);
        EXPECT_EQ(ret, E_SA_LOAD_FAILED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "LoadRemoteSATest002 FAILED";
    }
    GTEST_LOG_(INFO) << "LoadRemoteSATest002 end";
}

/**
 * @tc.name: LoadRemoteSATest003
 * @tc.desc: Verify the LoadRemoteSA function.
 * @tc.type: FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, LoadRemoteSATest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "LoadRemoteSATest003 start";
    try {
        std::string deviceId = "abc123";
        sptr<CloudDownloadCallbackMock> downloadCallback = sptr(new CloudDownloadCallbackMock());
        servicePtr_->remoteObjectMap_.insert(std::make_pair(deviceId, downloadCallback));
        int ret = servicePtr_->LoadRemoteSA(deviceId);
        servicePtr_->remoteObjectMap_.clear();
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "LoadRemoteSATest003 FAILED";
    }
    GTEST_LOG_(INFO) << "LoadRemoteSATest003 end";
}

/**
 * @tc.name: LoadRemoteSATest004
 * @tc.desc: Verify the LoadRemoteSA function.
 * @tc.type: FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, LoadRemoteSATest004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "LoadRemoteSATest004 start";
    try {
        std::string deviceId = "abcd1234";
        EXPECT_CALL(*saMgrClient_, GetSystemAbilityManager()).WillOnce(Return(saMgr_));
        sptr<CloudDownloadCallbackMock> downloadCallback = sptr(new CloudDownloadCallbackMock());
        EXPECT_CALL(*saMgr_, CheckSystemAbility(An<int32_t>(), An<const string &>()))
            .WillOnce(Return(downloadCallback));
        servicePtr_->remoteObjectMap_.clear();
        int ret = servicePtr_->LoadRemoteSA(deviceId);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "LoadRemoteSATest004 FAILED";
    }
    GTEST_LOG_(INFO) << "LoadRemoteSATest004 end";
}

/**
 * @tc.name: LoadRemoteSATest005
 * @tc.desc: Verify the LoadRemoteSA function.
 * @tc.type: FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, LoadRemoteSATest005, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "LoadRemoteSATest005 start";
    try {
        std::string deviceId = "abcde12345";
        EXPECT_CALL(*saMgrClient_, GetSystemAbilityManager()).WillOnce(Return(saMgr_));
        EXPECT_CALL(*saMgr_, CheckSystemAbility(An<int32_t>(), An<const string &>())).WillOnce(Return(nullptr));
        int ret = servicePtr_->LoadRemoteSA(deviceId);
        servicePtr_->remoteObjectMap_.clear();
        EXPECT_EQ(ret, E_SA_LOAD_FAILED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "LoadRemoteSATest005 FAILED";
    }
    GTEST_LOG_(INFO) << "LoadRemoteSATest005 end";
}

/**
 * @tc.name: LoadRemoteSATest006
 * @tc.desc: Verify the LoadRemoteSA function.
 * @tc.type: FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, LoadRemoteSATest006, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "LoadRemoteSATest006 start";
    try {
        std::string deviceId = "abcdef123456";
        EXPECT_CALL(*saMgrClient_, GetSystemAbilityManager()).WillOnce(Return(saMgr_));
        servicePtr_->remoteObjectMap_.insert(std::make_pair(deviceId, nullptr));
        EXPECT_CALL(*saMgr_, CheckSystemAbility(An<int32_t>(), An<const string &>())).WillOnce(Return(nullptr));
        int ret = servicePtr_->LoadRemoteSA(deviceId);
        servicePtr_->remoteObjectMap_.clear();
        EXPECT_EQ(ret, E_SA_LOAD_FAILED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "LoadRemoteSATest006 FAILED";
    }
    GTEST_LOG_(INFO) << "LoadRemoteSATest006 end";
}

/**
 * @tc.name: LoadRemoteSATest007
 * @tc.desc: Verify the LoadRemoteSA function.
 * @tc.type: FUNC
 * @tc.require: I6H5MH
 */
HWTEST_F(CloudSyncServiceTest, LoadRemoteSATest007, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "LoadRemoteSATest007 start";
    try {
        std::string deviceId = "abcdefg1234567";
        EXPECT_CALL(*saMgrClient_, GetSystemAbilityManager()).WillOnce(Return(saMgr_));
        servicePtr_->remoteObjectMap_.insert(std::make_pair(deviceId, nullptr));
        sptr<CloudDownloadCallbackMock> downloadCallback = sptr(new CloudDownloadCallbackMock());
        EXPECT_CALL(*saMgr_, CheckSystemAbility(An<int32_t>(), An<const string &>()))
            .WillOnce(Return(downloadCallback));
        int ret = servicePtr_->LoadRemoteSA(deviceId);
        servicePtr_->remoteObjectMap_.clear();
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "LoadRemoteSATest007 FAILED";
    }
    GTEST_LOG_(INFO) << "LoadRemoteSATest007 end";
}

/**
 * @tc.name:SetDeathRecipientTest001
 * @tc.desc:Verify the SetDeathRecipient function.
 * @tc.type:FUNC
 * @tc.require: IB3SLT
 */
HWTEST_F(CloudSyncServiceTest, SetDeathRecipientTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "SetDeathRecipientTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        sptr<CloudSyncCallbackMock> callback = sptr(new CloudSyncCallbackMock());
        servicePtr_->SetDeathRecipient(callback);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "SetDeathRecipientTest001 failed";
    }
    GTEST_LOG_(INFO) << "SetDeathRecipientTest001 end";
}

/**
 * @tc.name: HandleStartReasonTest001
 * @tc.desc: Verify the HandleStartReason function.
 * @tc.type: FUNC
 * @tc.require: IB3SLT
 */
HWTEST_F(CloudSyncServiceTest, HandleStartReasonTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "HandleStartReasonTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        SystemAbilityOnDemandReason startReason;
        startReason.reasonName_ = "load";
        servicePtr_->HandleStartReason(startReason);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "HandleStartReason failed";
    }
    GTEST_LOG_(INFO) << "HandleStartReasonTest001 end";
}

/**
 * @tc.name: HandleStartReasonTest002
 * @tc.desc: Verify the HandleStartReason function.
 * @tc.type: FUNC
 * @tc.require: IB3SLT
 */
HWTEST_F(CloudSyncServiceTest, HandleStartReasonTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "HandleStartReasonTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*saMgrClient_, GetSystemAbilityManager()).WillRepeatedly(Return(nullptr));
        EXPECT_CALL(*OsAccountMethodMock_, QueryActiveOsAccountIds(_)).WillOnce(Return(0));
        SystemAbilityOnDemandReason startReason;
        startReason.reasonName_ = "usual.event.SCREEN_OFF";
        servicePtr_->HandleStartReason(startReason);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "HandleStartReasonTest002 failed";
    }
    GTEST_LOG_(INFO) << "HandleStartReasonTest002 end";
}

/**
 * @tc.name: HandleStartReasonTest003
 * @tc.desc: Verify the HandleStartReason function.
 * @tc.type: FUNC
 * @tc.require: IB3SLT
 */
HWTEST_F(CloudSyncServiceTest, HandleStartReasonTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "HandleStartReasonTest003 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*saMgrClient_, GetSystemAbilityManager()).WillRepeatedly(Return(nullptr));
        EXPECT_CALL(*OsAccountMethodMock_, QueryActiveOsAccountIds(_)).WillOnce(Return(0));
        SystemAbilityOnDemandReason startReason;
        startReason.reasonName_ = "usual.event.POWER_CONNECTED";
        servicePtr_->HandleStartReason(startReason);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "HandleStartReasonTest003 failed";
    }
    GTEST_LOG_(INFO) << "HandleStartReasonTest003 end";
}

/**
 * @tc.name: InitTest001
 * @tc.desc: Verify the Init function.
 * @tc.type: FUNC
 * @tc.require: IB3SLT
 */
HWTEST_F(CloudSyncServiceTest, InitTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "InitTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        servicePtr_->Init();
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "InitTest001 failed";
    }
    GTEST_LOG_(INFO) << "InitTest001 end";
}

/**
 * @tc.name: SetProcessQosPriorityTest001
 * @tc.desc: Verify the SetProcessQosPriority function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, SetProcessQosPriorityTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "SetProcessQosPriorityTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        servicePtr_->SetProcessQosPriority();
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "SetProcessQosPriorityTest001 failed";
    }
    GTEST_LOG_(INFO) << "SetProcessQosPriorityTest001 end";
}

/**
 * @tc.name: GetBundleNameUserInfoTest001
 * @tc.desc: Verify the GetBundleNameUserInfo function.
 * @tc.type: FUNC
 * @tc.require: IB3SLT
 */
HWTEST_F(CloudSyncServiceTest, GetBundleNameUserInfoTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetBundleNameUserInfoTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        BundleNameUserInfo userInfo;
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_INVAL_ARG));
        int32_t ret = servicePtr_->GetBundleNameUserInfo(userInfo);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "GetBundleNameUserInfoTest001 failed";
    }
    GTEST_LOG_(INFO) << "GetBundleNameUserInfoTest001 end";
}

/**
 * @tc.name: StartDowngradeTest002
 * @tc.desc: Verify the StartDowngrade function.
 * @tc.type: FUNC
 * @tc.require: #NA
 */
HWTEST_F(CloudSyncServiceTest, StartDowngradeTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartDowngradeTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string bundleName = "com.ohos.aaa";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        sptr<DowngradeDlCallbackMock> callback = sptr(new DowngradeDlCallbackMock());
        auto ret = servicePtr_->StartDowngrade(bundleName, callback);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StartDowngradeTest002 failed";
    }
    GTEST_LOG_(INFO) << "StartDowngradeTest002 end";
}

/**
 * @tc.name: StopDowngradeTest001
 * @tc.desc: Verify the StopDowngrade function.
 * @tc.type: FUNC
 * @tc.require: #NA
 */
HWTEST_F(CloudSyncServiceTest, StopDowngradeTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StopDowngradeTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string bundleName = "com.ohos.aaa";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        auto ret = servicePtr_->StopDowngrade(bundleName);
        EXPECT_NE(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StopDowngradeTest001 failed";
    }
    GTEST_LOG_(INFO) << "StopDowngradeTest001 end";
}

/**
 * @tc.name: StopDowngradeTest002
 * @tc.desc: Verify the StopDowngrade function.
 * @tc.type: FUNC
 * @tc.require: #NA
 */
HWTEST_F(CloudSyncServiceTest, StopDowngradeTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StopDowngradeTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string bundleName = "com.ohos.aaa";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        auto ret = servicePtr_->StopDowngrade(bundleName);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StopDowngradeTest002 failed";
    }
    GTEST_LOG_(INFO) << "StopDowngradeTest002 end";
}

/**
 * @tc.name: GetCloudFileInfoTest001
 * @tc.desc: Verify the GetCloudFileInfo function.
 * @tc.type: FUNC
 * @tc.require: #NA
 */
HWTEST_F(CloudSyncServiceTest, GetCloudFileInfoTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetCloudFileInfoTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string bundleName = "com.ohos.aaa";
        CloudFileInfo cloudFileInfo;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        auto ret = servicePtr_->GetCloudFileInfo(bundleName, cloudFileInfo);
        EXPECT_NE(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "GetCloudFileInfoTest001 failed";
    }
    GTEST_LOG_(INFO) << "GetCloudFileInfoTest001 end";
}

/**
 * @tc.name: GetCloudFileInfoTest002
 * @tc.desc: Verify the GetCloudFileInfo function.
 * @tc.type: FUNC
 * @tc.require: #NA
 */
HWTEST_F(CloudSyncServiceTest, GetCloudFileInfoTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetCloudFileInfoTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string bundleName = "com.ohos.aaa";
        CloudFileInfo cloudFileInfo;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        auto ret = servicePtr_->GetCloudFileInfo(bundleName, cloudFileInfo);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "GetCloudFileInfoTest002 failed";
    }
    GTEST_LOG_(INFO) << "GetCloudFileInfoTest002 end";
}

/**
 * @tc.name: GetBundlesLocalFilePresentStatusTest001
 * @tc.desc: Verify the GetBundlesLocalFilePresentStatus function when permission denied.
 * @tc.type: FUNC
 * @tc.require: #NA
 */
HWTEST_F(CloudSyncServiceTest, GetBundlesLocalFilePresentStatusTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetBundlesLocalFilePresentStatusTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::vector<std::string> bundleNames = {"com.ohos.aaa"};
        std::vector<CloudSync::LocalFilePresentStatus> localFilePresentStatusList;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        auto ret = servicePtr_->GetBundlesLocalFilePresentStatus(bundleNames, localFilePresentStatusList);
        EXPECT_NE(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "GetBundlesLocalFilePresentStatusTest001 failed";
    }
    GTEST_LOG_(INFO) << "GetBundlesLocalFilePresentStatusTest001 end";
}

/**
 * @tc.name: GetBundlesLocalFilePresentStatusTest002
 * @tc.desc: Verify the GetBundlesLocalFilePresentStatus function when permission allowed and service returns OK.
 * @tc.type: FUNC
 * @tc.require: #NA
 */
HWTEST_F(CloudSyncServiceTest, GetBundlesLocalFilePresentStatusTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetBundlesLocalFilePresentStatusTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::vector<std::string> bundleNames = {"com.ohos.aaa"};
        std::vector<CloudSync::LocalFilePresentStatus> localFilePresentStatusList;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));
        auto ret = servicePtr_->GetBundlesLocalFilePresentStatus(bundleNames, localFilePresentStatusList);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "GetBundlesLocalFilePresentStatusTest002 failed";
    }
    GTEST_LOG_(INFO) << "GetBundlesLocalFilePresentStatusTest002 end";
}

/**
 * @tc.name: GetHistoryVersionList001
 * @tc.desc: Verify the GetHistoryVersionList function.
 * @tc.type: FUNC
 * @tc.require: ICGORT
 */
HWTEST_F(CloudSyncServiceTest, GetHistoryVersionList001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetHistoryVersionList001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        string uri;
        int32_t numLimit = 0;
        vector<HistoryVersion> historyVersionList;
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_INVAL_ARG));
        auto ret = servicePtr_->GetHistoryVersionList(uri, numLimit, historyVersionList);
        EXPECT_NE(ret, E_OK);

        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(0));
        EXPECT_CALL(*dfsuAccessToken_, GetPid()).WillOnce(Return(101));
        ret = servicePtr_->GetHistoryVersionList(uri, numLimit, historyVersionList);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "GetHistoryVersionList001 failed";
    }
    GTEST_LOG_(INFO) << "GetHistoryVersionList001 end";
}

/**
 * @tc.name: DownloadHistoryVersion001
 * @tc.desc: Verify the DownloadHistoryVersion function.
 * @tc.type: FUNC
 * @tc.require: ICGORT
 */
HWTEST_F(CloudSyncServiceTest, DownloadHistoryVersion001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "DownloadHistoryVersion001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        string uri;
        int64_t downloadId = 0;
        uint64_t versionId = 0;
        sptr<CloudDownloadCallbackMock> callback = sptr(new CloudDownloadCallbackMock());
        string versionUri;
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_INVAL_ARG));
        auto ret = servicePtr_->DownloadHistoryVersion(uri, downloadId, versionId, callback, versionUri);
        EXPECT_NE(ret, E_OK);

        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(0));
        EXPECT_CALL(*dfsuAccessToken_, GetPid()).WillOnce(Return(101));
        ret = servicePtr_->DownloadHistoryVersion(uri, downloadId, versionId, callback, versionUri);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "DownloadHistoryVersion001 failed";
    }
    GTEST_LOG_(INFO) << "DownloadHistoryVersion001 end";
}

/**
 * @tc.name: ReplaceFileWithHistoryVersion001
 * @tc.desc: Verify the ReplaceFileWithHistoryVersion function.
 * @tc.type: FUNC
 * @tc.require: ICGORT
 */
HWTEST_F(CloudSyncServiceTest, ReplaceFileWithHistoryVersion001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "ReplaceFileWithHistoryVersion001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        string oriUri;
        string uri;
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_INVAL_ARG));
        auto ret = servicePtr_->ReplaceFileWithHistoryVersion(oriUri, uri);
        EXPECT_NE(ret, E_OK);

        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(0));
        EXPECT_CALL(*dfsuAccessToken_, GetPid()).WillOnce(Return(101));
        ret = servicePtr_->ReplaceFileWithHistoryVersion(oriUri, uri);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "ReplaceFileWithHistoryVersion001 failed";
    }
    GTEST_LOG_(INFO) << "ReplaceFileWithHistoryVersion001 end";
}

/**
 * @tc.name: IsFileConflict001
 * @tc.desc: Verify the IsFileConflict function.
 * @tc.type: FUNC
 * @tc.require: ICGORT
 */
HWTEST_F(CloudSyncServiceTest, IsFileConflict001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "IsFileConflict001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        string uri;
        bool isConflict;
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_INVAL_ARG));
        auto ret = servicePtr_->IsFileConflict(uri, isConflict);
        EXPECT_NE(ret, E_OK);

        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(0));
        EXPECT_CALL(*dfsuAccessToken_, GetPid()).WillOnce(Return(101));
        ret = servicePtr_->IsFileConflict(uri, isConflict);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "IsFileConflict001 failed";
    }
    GTEST_LOG_(INFO) << "IsFileConflict001 end";
}

/**
 * @tc.name: ClearFileConflict001
 * @tc.desc: Verify the ClearFileConflict function.
 * @tc.type: FUNC
 * @tc.require: ICGORT
 */
HWTEST_F(CloudSyncServiceTest, ClearFileConflict001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "ClearFileConflict001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        string uri;
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_INVAL_ARG));
        auto ret = servicePtr_->ClearFileConflict(uri);
        EXPECT_NE(ret, E_OK);

        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(0));
        EXPECT_CALL(*dfsuAccessToken_, GetPid()).WillOnce(Return(101));
        ret = servicePtr_->ClearFileConflict(uri);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "ClearFileConflict001 failed";
    }
    GTEST_LOG_(INFO) << "ClearFileConflict001 end";
}

/**
 * @tc.name: CleanFileCacheInner001
 * @tc.desc: Verify the CleanFileCacheInner001 function.
 * @tc.type: FUNC
 * @tc.require: ICK6VD
 */
HWTEST_F(CloudSyncServiceTest, CleanFileCacheInner001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "CleanFileCacheInner001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        string uri;
        EXPECT_CALL(*dfsuAccessToken_, CheckUriPermission(_)).WillOnce(Return(false));
        auto ret = servicePtr_->CleanFileCacheInner(uri);
        EXPECT_EQ(ret, E_ILLEGAL_URI);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "CleanFileCacheInner001 failed";
    }
    GTEST_LOG_(INFO) << "CleanFileCacheInner001 end";
}

/**
 * @tc.name: CleanFileCacheInner002
 * @tc.desc: Verify the CleanFileCacheInner002 function.
 * @tc.type: FUNC
 * @tc.require: ICK6VD
 */
HWTEST_F(CloudSyncServiceTest, CleanFileCacheInner002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "CleanFileCacheInner002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        string uri;
        EXPECT_CALL(*dfsuAccessToken_, CheckUriPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_ILLEGAL_URI));
        auto ret = servicePtr_->CleanFileCacheInner(uri);
        EXPECT_EQ(ret, E_SERVICE_INNER_ERROR);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "CleanFileCacheInner002 failed";
    }
    GTEST_LOG_(INFO) << "CleanFileCacheInner002 end";
}

/**
 * @tc.name: CleanFileCacheInner003
 * @tc.desc: Verify the CleanFileCacheInner003 function.
 * @tc.type: FUNC
 * @tc.require: ICK6VD
 */
HWTEST_F(CloudSyncServiceTest, CleanFileCacheInner003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "CleanFileCacheInner003 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        string uri;
        EXPECT_CALL(*dfsuAccessToken_, CheckUriPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(0));
        auto ret = servicePtr_->CleanFileCacheInner(uri);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "CleanFileCacheInner003 failed";
    }
    GTEST_LOG_(INFO) << "CleanFileCacheInner003 end";
}

/**
 * @tc.name: StartFileCacheTest001
 * @tc.desc: Verify the StartFileCache function.
 * @tc.type: FUNC
 * @tc.require: ICK6VD
 */
HWTEST_F(CloudSyncServiceTest, StartFileCacheTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartFileCacheTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        string uri = "file://media/xxx";
        int64_t downloadId = 0;
        int32_t fieldkey = 0;
        int32_t timeout = -1;
        sptr<CloudSyncCallbackMock> callback = sptr(new CloudSyncCallbackMock());
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(-1));
        auto ret = servicePtr_->StartFileCache({uri}, downloadId, fieldkey, callback, timeout);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "StartFileCacheTest001 failed";
    }
    GTEST_LOG_(INFO) << "StartFileCacheTest001 end";
}

/**
 * @tc.name: StartFileCacheTest002
 * @tc.desc: Verify the StartFileCache function.
 * @tc.type: FUNC
 * @tc.require: ICK6VD
 */
HWTEST_F(CloudSyncServiceTest, StartFileCacheTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartFileCacheTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::vector<std::string> uris{"file://media/xxx"};
        int64_t downloadId = 0;
        int32_t fieldkey = 0;
        int32_t timeout = -1;
        sptr<CloudDownloadCallbackMock> downloadCallback = sptr(new CloudDownloadCallbackMock());
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(0));
        EXPECT_CALL(*dfsuAccessToken_, GetPid()).WillOnce(Return(101));
        auto ret = servicePtr_->StartFileCache(uris, downloadId, fieldkey, downloadCallback, timeout);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "StartFileCacheTest002 failed";
    }
    GTEST_LOG_(INFO) << "StartFileCacheTest002 end";
}

/**
 * @tc.name: StartDownloadFileTest001
 * @tc.desc: Verify the StartDownloadFile function.
 * @tc.type: FUNC
 * @tc.require: ICK6VD
 */
HWTEST_F(CloudSyncServiceTest, StartDownloadFileTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartDownloadFileTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        string uri;
        int64_t downloadId = 0;
        sptr<CloudDownloadCallbackMock> downloadCallback = sptr(new CloudDownloadCallbackMock());
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(0));
        EXPECT_CALL(*dfsuAccessToken_, GetPid()).WillOnce(Return(101));
        auto ret = servicePtr_->StartDownloadFile(uri, downloadCallback, downloadId);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "StartDownloadFileTest001 failed";
    }
    GTEST_LOG_(INFO) << "StartDownloadFileTest001 end";
}

/**
 * @tc.name: StartDownloadFileTest002
 * @tc.desc: Verify the StartDownloadFile function.
 * @tc.type: FUNC
 * @tc.require: ICK6VD
 */
HWTEST_F(CloudSyncServiceTest, StartDownloadFileTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartDownloadFileTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        string uri;
        int64_t downloadId = 0;
        sptr<CloudSyncCallbackMock> callback = sptr(new CloudSyncCallbackMock());
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(0));
        EXPECT_CALL(*dfsuAccessToken_, GetPid()).WillOnce(Return(101));
        auto ret = servicePtr_->StartDownloadFile(uri, callback, downloadId);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "StartDownloadFileTest002 failed";
    }
    GTEST_LOG_(INFO) << "StartDownloadFileTest002 end";
}

/**
 * @tc.name: StopFileCacheTest001
 * @tc.desc: Verify the StopFileCache function.
 * @tc.type: FUNC
 * @tc.require: ICK6VD
 */
HWTEST_F(CloudSyncServiceTest, StopFileCacheTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StopFileCacheTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        int64_t downloadId = 0;
        bool needClean = false;
        int32_t timeout = -1;
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(0));
        EXPECT_CALL(*dfsuAccessToken_, GetPid()).WillOnce(Return(101));
        auto ret = servicePtr_->StopFileCache(downloadId, needClean, timeout);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "StopFileCacheTest001 failed";
    }
    GTEST_LOG_(INFO) << "StopFileCacheTest001 end";
}

/**
 * @tc.name: DownloadFilesTest001
 * @tc.desc: Verify the DownloadFiles function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, DownloadFilesTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "DownloadFilesTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        int32_t userId = 100;
        const std::string bundleName = "com.ohos.test";
        std::string uri = "file://com.hmos.notepad/data/storage/el2/distributedfiles/dir/1.txt";
        AssetInfoObj assetInfoObj;
        assetInfoObj.uri = uri;
        std::vector<AssetInfoObj> assetInfoObjs;
        assetInfoObjs.push_back(assetInfoObj);
        std::vector<bool> assetResultMap;
        assetResultMap.push_back(true);
        int32_t connectTime = 1;

        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));

        CloudFile::CloudFileKit::instance_ = nullptr;

        auto ret = servicePtr_->DownloadFiles(userId, bundleName, assetInfoObjs, assetResultMap, connectTime);
        EXPECT_EQ(ret, E_NULLPTR);
        CloudFile::CloudFileKit::instance_ = new (std::nothrow) CloudFileKit();
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "DownloadFilesTest001 failed";
    }
    GTEST_LOG_(INFO) << "DownloadFilesTest001 end";
}

/**
 * @tc.name: DownloadFilesTest002
 * @tc.desc: Verify the DownloadFiles function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, DownloadFilesTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "DownloadFilesTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        int32_t userId = 100;
        const std::string bundleName = "com.ohos.test";
        std::string uri = "file://com.hmos.notepad/data/storage/el2/distributedfiles/dir/1.txt";
        AssetInfoObj assetInfoObj;
        assetInfoObj.uri = uri;
        std::vector<AssetInfoObj> assetInfoObjs;
        assetInfoObjs.push_back(assetInfoObj);
        std::vector<bool> assetResultMap;
        assetResultMap.push_back(true);
        int32_t connectTime = 1;
        auto cloudFileKitMock = new(nothrow)CloudFileKitMock();
        CloudFile::CloudFileKit::instance_ = cloudFileKitMock;

        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*cloudFileKitMock, GetCloudAssetsDownloader(_, _)).WillOnce(Return(nullptr));

        auto ret = servicePtr_->DownloadFiles(userId, bundleName, assetInfoObjs, assetResultMap, connectTime);
        EXPECT_EQ(ret, E_NULLPTR);
        delete cloudFileKitMock;
        CloudFile::CloudFileKit::instance_ = nullptr;
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "DownloadFilesTest002 failed";
    }
    GTEST_LOG_(INFO) << "DownloadFilesTest002 end";
}

/**
 * @tc.name: DownloadFilesTest003
 * @tc.desc: Verify the DownloadFiles function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, DownloadFilesTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "DownloadFilesTest003 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        int32_t userId = 100;
        const std::string bundleName = "com.ohos.test";
        std::string uri = "";
        AssetInfoObj assetInfoObj;
        assetInfoObj.uri = uri;
        std::vector<AssetInfoObj> assetInfoObjs;
        assetInfoObjs.push_back(assetInfoObj);
        std::vector<bool> assetResultMap;
        assetResultMap.push_back(true);
        int32_t connectTime = 1;
        auto cloudFileKitMock = new(nothrow)CloudFileKitMock();
        CloudFile::CloudFileKit::instance_ = cloudFileKitMock;

        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*cloudFileKitMock, GetCloudAssetsDownloader(_, _)).WillOnce(
                        Return(make_shared<CloudAssetsDownloader>(userId, bundleName)));

        auto ret = servicePtr_->DownloadFiles(userId, bundleName, assetInfoObjs, assetResultMap, connectTime);
        EXPECT_EQ(ret, E_INVAL_ARG);
        delete cloudFileKitMock;
        CloudFile::CloudFileKit::instance_ = nullptr;
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "DownloadFilesTest003 failed";
    }
    GTEST_LOG_(INFO) << "DownloadFilesTest003 end";
}

/**
 * @tc.name: RemovedCleanTest001
 * @tc.desc: Verify the RemovedClean function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, RemovedCleanTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RemovedCleanTest001 start";
    try {
        string bundleName = "test.bundle.name";
        int32_t userId = 1;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        auto ret = servicePtr_->RemovedClean(bundleName, userId);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "RemovedCleanTest001 failed";
    }
    GTEST_LOG_(INFO) << "RemovedCleanTest001 end";
}

/**
 * @tc.name: RemovedCleanTest002
 * @tc.desc: Verify the RemovedClean function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, RemovedCleanTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RemovedCleanTest002 start";
    try {
        string bundleName = "";
        int32_t userId = 2;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        auto ret = servicePtr_->RemovedClean(bundleName, userId);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "RemovedCleanTest002 failed";
    }
    GTEST_LOG_(INFO) << "RemovedCleanTest002 end";
}

/**
 * @tc.name: RemovedCleanTest003
 * @tc.desc: Verify the RemovedClean function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, RemovedCleanTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RemovedCleanTest003 start";
    try {
        string bundleName = "";
        int32_t userId = 1;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        auto ret = servicePtr_->RemovedClean(bundleName, userId);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "RemovedCleanTest003 failed";
    }
    GTEST_LOG_(INFO) << "RemovedCleanTest003 end";
}

/**
 * @tc.name: RemovedCleanTest004
 * @tc.desc: Verify the RemovedClean function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, RemovedCleanTest004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RemovedCleanTest004 start";
    try {
        string bundleName = "";
        int32_t userId = 3;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        auto ret = servicePtr_->RemovedClean(bundleName, userId);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "RemovedCleanTest004 failed";
    }
    GTEST_LOG_(INFO) << "RemovedCleanTest004 end";
}

/**
 * @tc.name: RemovedCleanTest005
 * @tc.desc: Verify the RemovedClean function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, RemovedCleanTest005, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RemovedCleanTest005 start";
    try {
        string bundleName = "";
        int32_t userId = 4;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        auto ret = servicePtr_->RemovedClean(bundleName, userId);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "RemovedCleanTest005 failed";
    }
    GTEST_LOG_(INFO) << "RemovedCleanTest005 end";
}

/**
 * @tc.name: HandleRemovedCleanTest001
 * @tc.desc: Verify the HandleRemovedClean function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, HandleRemovedCleanTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "HandleRemovedCleanTest001 start";
    try {
        string bundleName = "test.bundle.name";
        int32_t userId = 1;
        auto ret = servicePtr_->HandleRemovedClean(bundleName, userId);
        EXPECT_EQ(ret, 1);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "HandleRemovedCleanTest001 failed";
    }
    GTEST_LOG_(INFO) << "HandleRemovedCleanTest001 end";
}

/**
 * @tc.name: HandleRemovedCleanTest002
 * @tc.desc: Verify the HandleRemovedClean function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, HandleRemovedCleanTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "HandleRemovedCleanTest002 start";
    try {
        string bundleName = "";
        int32_t userId = 2;
        auto ret = servicePtr_->HandleRemovedClean(bundleName, userId);
        EXPECT_EQ(ret, 1);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "HandleRemovedCleanTest002 failed";
    }
    GTEST_LOG_(INFO) << "HandleRemovedCleanTest002 end";
}

/**
 * @tc.name: HandleRemovedCleanTest003
 * @tc.desc: Verify the HandleRemovedClean function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, HandleRemovedCleanTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "HandleRemovedCleanTest003 start";
    try {
        string bundleName = "";
        int32_t userId = 1;
        auto ret = servicePtr_->HandleRemovedClean(bundleName, userId);
        EXPECT_EQ(ret, 1);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "HandleRemovedCleanTest003 failed";
    }
    GTEST_LOG_(INFO) << "HandleRemovedCleanTest003 end";
}

/**
 * @tc.name: HandleRemovedCleanTest004
 * @tc.desc: Verify the HandleRemovedClean function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, HandleRemovedCleanTest004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "HandleRemovedCleanTest004 start";
    try {
        string bundleName = "";
        int32_t userId = 3;
        auto ret = servicePtr_->HandleRemovedClean(bundleName, userId);
        EXPECT_EQ(ret, 1);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "HandleRemovedCleanTest004 failed";
    }
    GTEST_LOG_(INFO) << "HandleRemovedCleanTest004 end";
}

/**
 * @tc.name: HandleRemovedCleanTest005
 * @tc.desc: Verify the HandleRemovedClean function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, HandleRemovedCleanTest005, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "HandleRemovedCleanTest005 start";
    try {
        string bundleName = "";
        int32_t userId = 4;
        auto ret = servicePtr_->HandleRemovedClean(bundleName, userId);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "HandleRemovedCleanTest005 failed";
    }
    GTEST_LOG_(INFO) << "HandleRemovedCleanTest005 end";
}

/**
 * @tc.name: IsFinishPullTest001
 * @tc.desc: Verify the IsFinishPull function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, IsFinishPullTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "IsFinishPullTest001 start";
    bool finishFlag;
    try {
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        auto ret = servicePtr_->IsFinishPull(finishFlag);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "IsFinishPullTest001 failed";
    }
    GTEST_LOG_(INFO) << "IsFinishPullTest001 end";
}

/**
 * @tc.name: IsFinishPullTest002
 * @tc.desc: Verify the IsFinishPull function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, IsFinishPullTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "IsFinishPullTest002 start";
    bool finishFlag;
    try {
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_INVAL_ARG));
        auto ret = servicePtr_->IsFinishPull(finishFlag);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "IsFinishPullTest002 failed";
    }
    GTEST_LOG_(INFO) << "IsFinishPullTest002 end";
}

/**
 * @tc.name: IsFinishPullTest003
 * @tc.desc: Verify the IsFinishPull function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, IsFinishPullTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "IsFinishPullTest003 start";
    bool finishFlag;
    try {
        EXPECT_CALL(*OsAccountMethodMock_, GetOsAccountType(_, _))
            .WillOnce(DoAll(SetArgReferee<1>(AccountSA::OsAccountType::MAINTENANCE), Return(0)));
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(135));
        auto ret = servicePtr_->IsFinishPull(finishFlag);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "IsFinishPullTest003 failed";
    }
    GTEST_LOG_(INFO) << "IsFinishPullTest003 end";
}

/**
 * @tc.name: IsFinishPullTest004
 * @tc.desc: Verify the IsFinishPull function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, IsFinishPullTest004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "IsFinishPullTest004 start";
    bool finishFlag;
    try {
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));
        auto ret = servicePtr_->IsFinishPull(finishFlag);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "IsFinishPullTest004 failed";
    }
    GTEST_LOG_(INFO) << "IsFinishPullTest004 end";
}

/**
 * @tc.name: IsFinishPullTest005
 * @tc.desc: Verify the IsFinishPull function.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, IsFinishPullTest005, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "IsFinishPullTest005 start";
    bool finishFlag;
    std::string bundleName = "";
    try {
        auto ret = servicePtr_->dataSyncManager_->IsFinishPull(100, bundleName, finishFlag);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "IsFinishPullTest005 failed";
    }
    GTEST_LOG_(INFO) << "IsFinishPullTest005 end";
}

/**
 * @tc.name: GetAclXattrBatchTest001
 * @tc.desc: Verify the GetAclXattrBatch function with permission denied.
 * @tc.type: FUNC
 * @tc.require: issue3881
 */
HWTEST_F(CloudSyncServiceTest, GetAclXattrBatchTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest001 start";
    try {
        bool isAccess = true;
        std::vector<std::string> filePaths = {"/storage/media/local/test/file1.txt"};
        std::vector<XattrResult> aclXattrResults;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        auto ret = servicePtr_->GetAclXattrBatch(isAccess, filePaths, aclXattrResults);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "GetAclXattrBatchTest001 failed";
    }
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest001 end";
}

/**
 * @tc.name: GetAclXattrBatchTest002
 * @tc.desc: Verify the GetAclXattrBatch function with invalid argument (exceeds MAX_PATH_SIZE).
 * @tc.type: FUNC
 * @tc.require: issue3881
 */
HWTEST_F(CloudSyncServiceTest, GetAclXattrBatchTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest002 start";
    try {
        bool isAccess = false;
        std::vector<std::string> filePaths(21, "/storage/media/local/test/file1.txt"); // MAX_PATH_SIZE is 20
        std::vector<XattrResult> aclXattrResults;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        auto ret = servicePtr_->GetAclXattrBatch(isAccess, filePaths, aclXattrResults);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "GetAclXattrBatchTest002 failed";
    }
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest002 end";
}

/**
 * @tc.name: GetAclXattrBatchTest003
 * @tc.desc: Verify the GetAclXattrBatch function with success.
 * @tc.type: FUNC
 * @tc.require: issue3881
 */
HWTEST_F(CloudSyncServiceTest, GetAclXattrBatchTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest003 start";
    try {
        bool isAccess = true;
        std::vector<std::string> filePaths = {"/storage/media/local/test/file1.txt",
                                              "/storage/media/local/test/file2.txt"};
        std::vector<XattrResult> aclXattrResults;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillRepeatedly(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillRepeatedly(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillRepeatedly(Return(100));

        // Mock realpath to return nullptr (file doesn't exist in test environment)
        EXPECT_CALL(*sysMock_, realpath(_, _)).Times(2).WillRepeatedly(Return(nullptr));

        auto ret = servicePtr_->GetAclXattrBatch(isAccess, filePaths, aclXattrResults);
        EXPECT_EQ(ret, E_OK);
        EXPECT_EQ(aclXattrResults.size(), 2);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "GetAclXattrBatchTest003 failed";
    }
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest003 end";
}

/**
 * @tc.name: GetAclXattrBatchTest004
 * @tc.desc: Verify the GetAclXattrBatch function with isAccess = false.
 * @tc.type: FUNC
 * @tc.require: issue3881
 */
HWTEST_F(CloudSyncServiceTest, GetAclXattrBatchTest004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest004 start";
    try {
        bool isAccess = false;
        std::vector<std::string> filePaths = {"/storage/media/local/test/file1.txt"};
        std::vector<XattrResult> aclXattrResults;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));

        // Mock realpath to return nullptr (file doesn't exist in test environment)
        EXPECT_CALL(*sysMock_, realpath(_, _)).WillOnce(Return(nullptr));

        auto ret = servicePtr_->GetAclXattrBatch(isAccess, filePaths, aclXattrResults);
        EXPECT_EQ(ret, E_OK);
        EXPECT_EQ(aclXattrResults.size(), 1);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "GetAclXattrBatchTest004 failed";
    }
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest004 end";
}

/**
 * @tc.name: GetAclXattrBatchTest005
 * @tc.desc: Verify the GetAclXattrBatch function with invalid path prefix.
 * @tc.type: FUNC
 * @tc.require: issue3881
 */
HWTEST_F(CloudSyncServiceTest, GetAclXattrBatchTest005, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest005 start";
    try {
        bool isAccess = true;
        std::vector<std::string> filePaths = {"/invalid/path/file.txt"};
        std::vector<XattrResult> aclXattrResults;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));
        auto ret = servicePtr_->GetAclXattrBatch(isAccess, filePaths, aclXattrResults);
        EXPECT_EQ(ret, E_OK);
        EXPECT_EQ(aclXattrResults.size(), 1);
        EXPECT_FALSE(aclXattrResults[0].isSuccess);
        EXPECT_TRUE(aclXattrResults[0].xattrValue.empty());
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "GetAclXattrBatchTest005 failed";
    }
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest005 end";
}

/**
 * @tc.name: GetAclXattrBatchTest006
 * @tc.desc: Verify the GetAclXattrBatch function when realpath fails.
 * @tc.type: FUNC
 * @tc.require: issue3881
 */
HWTEST_F(CloudSyncServiceTest, GetAclXattrBatchTest006, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest006 start";
    try {
        bool isAccess = true;
        std::vector<std::string> filePaths = {"/storage/media/local/test/file.txt"};
        std::vector<XattrResult> aclXattrResults;

        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));

        // Mock realpath to return nullptr (simulating failure)
        EXPECT_CALL(*sysMock_, realpath(_, _)).WillOnce(Return(nullptr));

        auto ret = servicePtr_->GetAclXattrBatch(isAccess, filePaths, aclXattrResults);
        EXPECT_EQ(ret, E_OK);
        EXPECT_EQ(aclXattrResults.size(), 1);
        EXPECT_FALSE(aclXattrResults[0].isSuccess);
        EXPECT_TRUE(aclXattrResults[0].xattrValue.empty());
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "GetAclXattrBatchTest006 failed";
    }
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest006 end";
}

/**
 * @tc.name: GetAclXattrBatchTest007
 * @tc.desc: Verify the GetAclXattrBatch function with empty file list.
 * @tc.type: FUNC
 * @tc.require: issue3881
 */
HWTEST_F(CloudSyncServiceTest, GetAclXattrBatchTest007, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest007 start";
    try {
        bool isAccess = true;
        std::vector<std::string> filePaths;
        std::vector<XattrResult> aclXattrResults;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        auto ret = servicePtr_->GetAclXattrBatch(isAccess, filePaths, aclXattrResults);
        EXPECT_EQ(ret, E_OK);
        EXPECT_EQ(aclXattrResults.size(), 0);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "GetAclXattrBatchTest007 failed";
    }
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest007 end";
}

/**
 * @tc.name: GetAclXattrBatchTest008
 * @tc.desc: Verify the GetAclXattrBatch function when realpath returns invalid path.
 * @tc.type: FUNC
 * @tc.require: issue3881
 */
HWTEST_F(CloudSyncServiceTest, GetAclXattrBatchTest008, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest008 start";
    try {
        bool isAccess = true;
        std::vector<std::string> filePaths = {"/storage/media/local/test/file.txt"};
        std::vector<XattrResult> aclXattrResults;

        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));

        // Initialize static variable for invalid path
        std::fill(std::begin(invalidPath_), std::end(invalidPath_), '\0');
        const char* tempPath = "/invalid/resolved/path";
        std::copy(tempPath, tempPath + std::strlen(tempPath), invalidPath_);

        // Mock realpath to return a path that doesn't start with hmfsPrefix and fill in resolved_path
        EXPECT_CALL(*sysMock_, realpath(_, _))
            .WillOnce(testing::DoAll(
                testing::WithArgs<1>(testing::Invoke([this](char* resolvedPath) {
                    if (resolvedPath) {
                        std::fill(resolvedPath, resolvedPath + PATH_MAX + 1, '\0');
                        std::copy(std::begin(invalidPath_),
                            std::begin(invalidPath_) + std::strlen(invalidPath_), resolvedPath);
                    }
                })),
                testing::Return(invalidPath_)
            ));

        auto ret = servicePtr_->GetAclXattrBatch(isAccess, filePaths, aclXattrResults);
        EXPECT_EQ(ret, E_OK);
        EXPECT_EQ(aclXattrResults.size(), 1);
        EXPECT_FALSE(aclXattrResults[0].isSuccess);
        EXPECT_TRUE(aclXattrResults[0].xattrValue.empty());
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "GetAclXattrBatchTest008 failed";
    }
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest008 end";
}

/**
 * @tc.name: GetAclXattrBatchTest009
 * @tc.desc: Verify the GetAclXattrBatch function with successful xattr retrieval.
 * @tc.type: FUNC
 * @tc.require: issue3881
 */
HWTEST_F(CloudSyncServiceTest, GetAclXattrBatchTest011, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest011 start";
    try {
        bool isAccess = true;
        std::vector<std::string> filePaths = {"/storage/media/local/test/file.txt"};
        std::vector<XattrResult> aclXattrResults;

        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));

        // Clear and initialize static variable for valid path
        std::fill(std::begin(validPath1_), std::end(validPath1_), '\0');
        const char* tempPath1 = "/data/service/el2/100/hmdfs/account/test/file.txt";
        std::copy(tempPath1, tempPath1 + std::strlen(tempPath1), validPath1_);

        // Mock realpath to return valid path and fill in resolved_path parameter
        EXPECT_CALL(*sysMock_, realpath(_, _))
            .WillOnce(testing::DoAll(
                testing::WithArgs<1>(testing::Invoke([this](char* resolvedPath) {
                    if (resolvedPath) {
                        std::fill(resolvedPath, resolvedPath + PATH_MAX + 1, '\0');
                        std::copy(std::begin(validPath1_),
                            std::begin(validPath1_) + std::strlen(validPath1_), resolvedPath);
                    }
                })),
                testing::Return(validPath1_)
            ));

        // Mock getxattr: successful retrieval
        std::vector<uint8_t> expectedValue = {0x01, 0x02, 0x03, 0x04, 0x05};

        // Use a lambda to handle both getxattr calls
        int callCount = 0;
        auto getxattrFunc = [&expectedValue, &callCount](const char *, const char *, void *value, size_t size) -> int {
            callCount++;
            if (callCount == 1) {
                // First call: get size
                return expectedValue.size();
            } else if (callCount == 2 && value != nullptr && size >= expectedValue.size()) {
                // Second call: get value
                std::copy(expectedValue.begin(), expectedValue.end(), static_cast<uint8_t*>(value));
                return expectedValue.size();
            }
            return -1;
        };

        EXPECT_CALL(*sysMock_, getxattr(_, _, testing::_, testing::_))
            .Times(2)
            .WillRepeatedly(testing::Invoke(getxattrFunc));

        auto ret = servicePtr_->GetAclXattrBatch(isAccess, filePaths, aclXattrResults);
        EXPECT_EQ(ret, E_OK);
        EXPECT_EQ(aclXattrResults.size(), 1);
        EXPECT_TRUE(aclXattrResults[0].isSuccess);
        // The GetXattrValue function creates a buffer of size+1, so there's an extra '\0' at the end
        std::vector<uint8_t> expectedValueWithNull = {0x01, 0x02, 0x03, 0x04, 0x05, 0x00};
        EXPECT_EQ(aclXattrResults[0].xattrValue, expectedValueWithNull);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "GetAclXattrBatchTest011 failed";
    }
    GTEST_LOG_(INFO) << "GetAclXattrBatchTest011 end";
}

/**
 * @tc.name: GetDowngradeTaskStateTest001
 * @tc.desc: Verify the GetDowngradeDownloadTaskState function when permission denied.
 * @tc.type: FUNC
 * @tc.require: #NA
 */
HWTEST_F(CloudSyncServiceTest, GetDowngradeTaskStateTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetDowngradeTaskStateTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::vector<std::string> bundleNames = {"com.ohos.aaa"};
        std::vector<CloudSync::DowngradeProgress> downgradeProgressList;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        auto ret = servicePtr_->GetDowngradeDownloadTaskState(bundleNames, downgradeProgressList);
        EXPECT_NE(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "GetDowngradeTaskStateTest001 failed";
    }
    GTEST_LOG_(INFO) << "GetDowngradeTaskStateTest001 end";
}

/**
 * @tc.name: GetDowngradeTaskStateTest002
 * @tc.desc: Verify the GetDowngradeDownloadTaskState function with success.
 * @tc.type: FUNC
 * @tc.require: #NA
 */
HWTEST_F(CloudSyncServiceTest, GetDowngradeTaskStateTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetDowngradeTaskStateTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::vector<std::string> bundleNames = {"com.ohos.aaa", "com.ohos.photos"};
        std::vector<CloudSync::DowngradeProgress> downgradeProgressList;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));
        auto ret = servicePtr_->GetDowngradeDownloadTaskState(bundleNames, downgradeProgressList);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "GetDowngradeTaskStateTest002 failed";
    }
    GTEST_LOG_(INFO) << "GetDowngradeTaskStateTest002 end";
}

/**
 * @tc.name: SetMediaPreSharedTestTest001
 * @tc.desc: Verify the SetMediaPreSharedTest function.
 * @tc.type: FUNC
 * @tc.require: issues2997
 */
HWTEST_F(CloudSyncServiceTest, SetMediaPreSharedTestTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "SetMediaPreSharedTest001 start";
    try {
        std::string albumId;
        std::string albumName;
        std::string localPath;
        MockGetTokenTypeFlag(TOKEN_HAP);
        auto ret = servicePtr_->SetMediaPreShared(albumId, albumName, localPath);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);

        MockGetTokenTypeFlag(TOKEN_NATIVE);
        ret = servicePtr_->SetMediaPreShared(albumId, albumName, localPath);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);

        g_uid = 7500;
        albumId = "err";
        ret = servicePtr_->SetMediaPreShared(albumId, albumName, localPath);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "SetMediaPreSharedTest001 failed";
    }
    GTEST_LOG_(INFO) << "SetMediaPreSharedTest001 end";
}

/**
 * @tc.name: StartTransferTest001
 * @tc.desc: Verify the StartTransfer function when permission denied.
 * @tc.type: FUNC
 * @tc.require: issueTDD001
 */
HWTEST_F(CloudSyncServiceTest, StartTransferTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartTransferTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string bundleName = "com.ohos.test";
        std::string targetUri = "file://docs/storage/Users/currentUser/test";
        sptr<DowngradeDlCallbackMock> callback = sptr(new DowngradeDlCallbackMock());
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        auto ret = servicePtr_->StartTransfer(bundleName, targetUri, callback);
        EXPECT_NE(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StartTransferTest001 failed";
    }
    GTEST_LOG_(INFO) << "StartTransferTest001 end";
}

/**
 * @tc.name: StartTransferTest002
 * @tc.desc: Verify the StartTransfer function with success.
 * @tc.type: FUNC
 * @tc.require: issueTDD001
 */
HWTEST_F(CloudSyncServiceTest, StartTransferTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartTransferTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string bundleName = "com.ohos.test";
        std::string targetUri = "file://docs/storage/Users/currentUser/test";
        sptr<DowngradeDlCallbackMock> callback = sptr(new DowngradeDlCallbackMock());
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        auto ret = servicePtr_->StartTransfer(bundleName, targetUri, callback);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StartTransferTest002 failed";
    }
    GTEST_LOG_(INFO) << "StartTransferTest002 end";
}

/**
 * @tc.name: PauseUploadTest001
 * @tc.desc: Verify the PauseUpload function with success.
 * @tc.type: FUNC
 * @tc.require: issueIC7I52
 */
HWTEST_F(CloudSyncServiceTest, PauseUploadTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "PauseUploadTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string uri = "file://com.example.test/path1";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));
        auto ret = servicePtr_->PauseUpload(uri);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "PauseUploadTest001 failed";
    }
    GTEST_LOG_(INFO) << "PauseUploadTest001 end";
}

/**
 * @tc.name: PauseUploadTest002
 * @tc.desc: Verify the PauseUpload function with permission denied.
 * @tc.type: FUNC
 * @tc.require: issueIC7I52
 */
HWTEST_F(CloudSyncServiceTest, PauseUploadTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "PauseUploadTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string uri = "file://com.example.test/path1";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        auto ret = servicePtr_->PauseUpload(uri);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "PauseUploadTest002 failed";
    }
    GTEST_LOG_(INFO) << "PauseUploadTest002 end";
}

/**
 * @tc.name: PauseUploadTest003
 * @tc.desc: Verify the PauseUpload function with permission denied.
 * @tc.type: FUNC
 * @tc.require: issueIC7I52
 */
HWTEST_F(CloudSyncServiceTest, PauseUploadTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "PauseUploadTest003 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string uri = "file://com.example.test/path1";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_INVAL_ARG));
        auto ret = servicePtr_->PauseUpload(uri);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "PauseUploadTest003 failed";
    }
    GTEST_LOG_(INFO) << "PauseUploadTest003 end";
}

/**
 * @tc.name: ResumeUploadTest001
 * @tc.desc: Verify the ResumeUpload function with success.
 * @tc.type: FUNC
 * @tc.require: issueIC7I52
 */
HWTEST_F(CloudSyncServiceTest, ResumeUploadTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "ResumeUploadTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string uri = "file://com.example.test/path1";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));
        auto ret = servicePtr_->ResumeUpload(uri);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "ResumeUploadTest001 failed";
    }
    GTEST_LOG_(INFO) << "ResumeUploadTest001 end";
}

/**
 * @tc.name: ResumeUploadTest002
 * @tc.desc: Verify the ResumeUpload function with permission denied.
 * @tc.type: FUNC
 * @tc.require: issueIC7I52
 */
HWTEST_F(CloudSyncServiceTest, ResumeUploadTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "ResumeUploadTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string uri = "file://com.example.test/path1";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        auto ret = servicePtr_->ResumeUpload(uri);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "ResumeUploadTest002 failed";
    }
    GTEST_LOG_(INFO) << "ResumeUploadTest002 end";
}

/**
 * @tc.name: ResumeUploadTest003
 * @tc.desc: Verify the ResumeUpload function with permission denied.
 * @tc.type: FUNC
 * @tc.require: issueIC7I52
 */
HWTEST_F(CloudSyncServiceTest, ResumeUploadTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "ResumeUploadTest003 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        std::string uri = "file://com.example.test/path1";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_INVAL_ARG));
        auto ret = servicePtr_->ResumeUpload(uri);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "ResumeUploadTest003 failed";
    }
    GTEST_LOG_(INFO) << "ResumeUploadTest003 end";
}

/**
 * @tc.name: NotifyEventChangeTest001
 * @tc.desc: Verify the NotifyEventChange function with permission denied.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, NotifyEventChangeTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "NotifyEventChangeTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        int32_t userId = 100;
        std::string eventId = "test_event";
        std::string extraData = "{}";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        auto ret = servicePtr_->NotifyEventChange(userId, eventId, extraData);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "NotifyEventChangeTest001 failed";
    }
    GTEST_LOG_(INFO) << "NotifyEventChangeTest001 end";
}

/**
 * @tc.name: NotifyEventChangeTest002
 * @tc.desc: Verify the NotifyEventChange function when caller is not system app.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, NotifyEventChangeTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "NotifyEventChangeTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        int32_t userId = 100;
        std::string eventId = "test_event";
        std::string extraData = "{}";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(false));
        auto ret = servicePtr_->NotifyEventChange(userId, eventId, extraData);
        EXPECT_EQ(ret, E_PERMISSION_SYSTEM);
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "NotifyEventChangeTest002 failed";
    }
    GTEST_LOG_(INFO) << "NotifyEventChangeTest002 end";
}

/**
 * @tc.name: NotifyEventChangeTest003
 * @tc.desc: Verify the NotifyEventChange function when CloudFileKit instance is nullptr.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, NotifyEventChangeTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "NotifyEventChangeTest003 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        int32_t userId = 100;
        std::string eventId = "test_event";
        std::string extraData = "{}";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        CloudFile::CloudFileKit *savedInstance = CloudFile::CloudFileKit::instance_;
        CloudFile::CloudFileKit::instance_ = nullptr;
        auto ret = servicePtr_->NotifyEventChange(userId, eventId, extraData);
        EXPECT_EQ(ret, E_NULLPTR);
        CloudFile::CloudFileKit::instance_ = savedInstance;
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "NotifyEventChangeTest003 failed";
    }
    GTEST_LOG_(INFO) << "NotifyEventChangeTest003 end";
}

/**
 * @tc.name: NotifyEventChangeTest004
 * @tc.desc: Verify the NotifyEventChange function when ResolveNotificationEvent fails.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, NotifyEventChangeTest004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "NotifyEventChangeTest004 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        int32_t userId = 100;
        std::string eventId = "test_event";
        std::string extraData = "{}";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        auto cloudFileKitMock = new (nothrow) CloudFileKitMock();
        CloudFile::CloudFileKit::instance_ = cloudFileKitMock;
        EXPECT_CALL(*cloudFileKitMock, ResolveNotificationEvent(_, _, _, _)).WillOnce(Return(E_INVAL_ARG));
        auto ret = servicePtr_->NotifyEventChange(userId, eventId, extraData);
        EXPECT_EQ(ret, E_CLOUD_SDK);
        delete cloudFileKitMock;
        CloudFile::CloudFileKit::instance_ = nullptr;
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "NotifyEventChangeTest004 failed";
    }
    GTEST_LOG_(INFO) << "NotifyEventChangeTest004 end";
}

/**
 * @tc.name: NotifyEventChangeTest005
 * @tc.desc: Verify the NotifyEventChange function without a reset cursor type.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, NotifyEventChangeTest005, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "NotifyEventChangeTest005 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        int32_t userId = 100;
        std::string eventId = "test_event";
        std::string extraData = "{}";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        auto cloudFileKitMock = new (nothrow) CloudFileKitMock();
        CloudFile::CloudFileKit::instance_ = cloudFileKitMock;
        EXPECT_CALL(*cloudFileKitMock, ResolveNotificationEvent(_, _, _, _))
            .WillOnce(DoAll(SetArgReferee<RESOLVE_EVENT_BUNDLE_NAME_ARG_INDEX>("com.ohos.photos"),
                SetArgReferee<RESOLVE_EVENT_TRACE_ID_ARG_INDEX>("traceId"), Return(E_OK)));
        auto ret = servicePtr_->NotifyEventChange(userId, eventId, extraData);
        EXPECT_EQ(ret, E_OK);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        delete cloudFileKitMock;
        CloudFile::CloudFileKit::instance_ = nullptr;
    } catch (...) {
        EXPECT_FALSE(true);
        GTEST_LOG_(INFO) << "NotifyEventChangeTest005 failed";
    }
    GTEST_LOG_(INFO) << "NotifyEventChangeTest005 end";
}

void CloudSyncServiceTest::VerifyNotifyEventCursorReset(const std::string &extraData, bool resetCursor)
{
    SCOPED_TRACE(extraData);
    constexpr int32_t userId = 100;
    auto dataSyncManager = make_shared<NotifyEventDataSyncManagerMock>();
    auto service = sptr(new CloudSyncService(SA_ID));
    service->dataSyncManager_ = dataSyncManager;
    auto syncDone = make_shared<std::promise<void>>();
    auto syncFuture = syncDone->get_future();

    EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
    EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
    CloudFileKitMock cloudFileKitMock;
    auto savedInstance = CloudFile::CloudFileKit::instance_;
    CloudFile::CloudFileKit::instance_ = &cloudFileKitMock;
    EXPECT_CALL(cloudFileKitMock, ResolveNotificationEvent(userId, extraData, _, _))
        .WillOnce(DoAll(SetArgReferee<RESOLVE_EVENT_BUNDLE_NAME_ARG_INDEX>("com.ohos.photos"),
            SetArgReferee<RESOLVE_EVENT_TRACE_ID_ARG_INDEX>("traceId"), Return(E_OK)));
    Sequence sequence;
    EXPECT_CALL(*dataSyncManager, ResetCursor(SHARED_ALBUM_BUNDLE_NAME, userId, true))
        .Times(resetCursor ? 1 : 0).InSequence(sequence);
    EXPECT_CALL(*dataSyncManager,
        TryStopSync("com.ohos.photos", userId, false, SyncTriggerType::CLOUD_TRIGGER))
        .Times(resetCursor ? 1 : 0).InSequence(sequence);
    EXPECT_CALL(*dataSyncManager,
        TriggerStartSync("com.ohos.photos", userId, SyncMode::NORMAL, SyncTriggerType::CLOUD_TRIGGER,
            "traceId", ""))
        .InSequence(sequence)
        .WillOnce(Invoke([syncDone]() {
            syncDone->set_value_at_thread_exit();
            return E_OK;
        }));

    EXPECT_EQ(service->NotifyEventChange(userId, "test_event", extraData), E_OK);
    CloudFile::CloudFileKit::instance_ = savedInstance;
    ASSERT_EQ(syncFuture.wait_for(std::chrono::seconds(NOTIFY_EVENT_SYNC_TIMEOUT_SECONDS)),
        std::future_status::ready);
    EXPECT_TRUE(Mock::VerifyAndClearExpectations(dataSyncManager.get()));
}

void CloudSyncServiceTest::VerifyNotifyEventTryStop(const std::string &extraData, bool tryStop)
{
    SCOPED_TRACE(extraData);
    constexpr int32_t userId = 100;
    auto dataSyncManager = make_shared<NotifyEventDataSyncManagerMock>();
    auto service = sptr(new CloudSyncService(SA_ID));
    service->dataSyncManager_ = dataSyncManager;
    auto syncDone = make_shared<std::promise<void>>();
    auto syncFuture = syncDone->get_future();

    EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
    EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
    CloudFileKitMock cloudFileKitMock;
    auto savedInstance = CloudFile::CloudFileKit::instance_;
    CloudFile::CloudFileKit::instance_ = &cloudFileKitMock;
    EXPECT_CALL(cloudFileKitMock, ResolveNotificationEvent(userId, extraData, _, _))
        .WillOnce(DoAll(SetArgReferee<RESOLVE_EVENT_BUNDLE_NAME_ARG_INDEX>("com.ohos.photos"),
            SetArgReferee<RESOLVE_EVENT_TRACE_ID_ARG_INDEX>("traceId"), Return(E_OK)));
    Sequence sequence;
    EXPECT_CALL(*dataSyncManager,
        TryStopSync("com.ohos.photos", userId, false, SyncTriggerType::CLOUD_TRIGGER))
        .Times(tryStop ? 1 : 0).InSequence(sequence);
    EXPECT_CALL(*dataSyncManager,
        TriggerStartSync("com.ohos.photos", userId, SyncMode::NORMAL, SyncTriggerType::CLOUD_TRIGGER,
            "traceId", ""))
        .InSequence(sequence)
        .WillOnce(Invoke([syncDone]() {
            syncDone->set_value_at_thread_exit();
            return E_OK;
        }));

    EXPECT_EQ(service->NotifyEventChange(userId, "test_event", extraData), E_OK);
    CloudFile::CloudFileKit::instance_ = savedInstance;
    ASSERT_EQ(syncFuture.wait_for(std::chrono::seconds(NOTIFY_EVENT_SYNC_TIMEOUT_SECONDS)),
        std::future_status::ready);
    EXPECT_TRUE(Mock::VerifyAndClearExpectations(dataSyncManager.get()));
}

/**
 * @tc.name: NotifyEventChangeTest006
 * @tc.desc: Verify cursor reset is controlled by body.type in the extraData data string.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, NotifyEventChangeTest006, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "NotifyEventChangeTest006 start";
    const std::vector<std::pair<std::string, bool>> testCases = {
        {R"({"data":"{\"body\":{\"type\":\"reset_cursor\"}}"})", true},
        {R"({"header":{"token":"123456"},
            "data":"{\"userId\":\"100\",\"body\":{\"type\":\"reset_cursor\"}}"})", true},
        {R"({"data":"{\"body\":{\"type\":\"other\"}}"})", false},
        {R"({"data":"{\"body\":{\"type\":\"\"}}"})", false},
    };
    for (const auto &[extraData, resetCursor] : testCases) {
        VerifyNotifyEventCursorReset(extraData, resetCursor);
    }
    GTEST_LOG_(INFO) << "NotifyEventChangeTest006 end";
}

/**
 * @tc.name: NotifyEventChangeTest007
 * @tc.desc: Verify invalid outer JSON, missing data and non-string data do not reset the cursor.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, NotifyEventChangeTest007, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "NotifyEventChangeTest007 start";
    const std::vector<std::string> testCases = {
        "", "invalid json", "null", "[]", "{}",
        R"({"data":null})", R"({"data":123})", R"({"data":true})", R"({"data":[]})",
        R"({"data":{"body":{"type":"reset_cursor"}}})",
    };
    for (const auto &extraData : testCases) {
        VerifyNotifyEventCursorReset(extraData, false);
    }
    GTEST_LOG_(INFO) << "NotifyEventChangeTest007 end";
}

/**
 * @tc.name: NotifyEventChangeTest008
 * @tc.desc: Verify invalid inner JSON, missing body and non-object body do not reset the cursor.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, NotifyEventChangeTest008, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "NotifyEventChangeTest008 start";
    const std::vector<std::string> testCases = {
        R"({"data":""})", R"({"data":"invalid json"})", R"({"data":"null"})", R"({"data":"[]"})",
        R"({"data":"{}"})",
        R"({"data":"{\"body\":null}"})", R"({"data":"{\"body\":[]}"})",
        R"({"data":"{\"body\":123}"})", R"({"data":"{\"body\":true}"})",
        R"({"data":"{\"body\":\"reset_cursor\"}"})",
    };
    for (const auto &extraData : testCases) {
        VerifyNotifyEventCursorReset(extraData, false);
    }
    GTEST_LOG_(INFO) << "NotifyEventChangeTest008 end";
}

/**
 * @tc.name: NotifyEventChangeTest009
 * @tc.desc: Verify missing type and non-string type do not reset the cursor.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, NotifyEventChangeTest009, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "NotifyEventChangeTest009 start";
    const std::vector<std::string> testCases = {
        R"({"data":"{\"body\":{}}"})",
        R"({"data":"{\"body\":{\"type\":null}}"})",
        R"({"data":"{\"body\":{\"type\":123}}"})",
        R"({"data":"{\"body\":{\"type\":true}}"})",
        R"({"data":"{\"body\":{\"type\":[\"reset_cursor\"]}}"})",
        R"({"data":"{\"body\":{\"type\":{\"value\":\"reset_cursor\"}}}"})",
    };
    for (const auto &extraData : testCases) {
        VerifyNotifyEventCursorReset(extraData, false);
    }
    GTEST_LOG_(INFO) << "NotifyEventChangeTest009 end";
}

/**
 * @tc.name: NotifyEventChangeTest010
 * @tc.desc: Verify try-stop yield is controlled by databaseScopes containing private.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, NotifyEventChangeTest010, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "NotifyEventChangeTest010 start";
    const std::vector<std::pair<std::string, bool>> testCases = {
        {R"({"data":"{\"databaseScopes\":\"[\\\"private\\\"]\"}"})", true},
        {R"({"data":"{\"databaseScopes\":\"[\\\"private\\\",\\\"shared\\\"]\"}"})", true},
        {R"({"data":"{\"databaseScopes\":\"[\\\"shared\\\"]\"}"})", false},
        {R"({"data":"{}"})", false},
    };
    for (const auto &[extraData, tryStop] : testCases) {
        VerifyNotifyEventTryStop(extraData, tryStop);
    }
    GTEST_LOG_(INFO) << "NotifyEventChangeTest010 end";
}

/**
 * @tc.name: NotifyEventChangeTest011
 * @tc.desc: Verify invalid event content never triggers try-stop yield.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, NotifyEventChangeTest011, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "NotifyEventChangeTest011 start";
    const std::vector<std::string> testCases = {
        "", "invalid json", "null", "[]", "{}",
        R"({"data":null})", R"({"data":123})", R"({"data":true})", R"({"data":[]})",
        R"({"data":"{}"})",
        R"({"data":"{\"databaseScopes\":null}"})",
        R"({"data":"{\"databaseScopes\":123}"})",
        R"({"data":"{\"databaseScopes\":\"not json\"}"})",
        R"({"data":"{\"databaseScopes\":\"{}\"}"})",
        R"({"data":"{\"databaseScopes\":\"[123]\"}"})",
    };
    for (const auto &extraData : testCases) {
        VerifyNotifyEventTryStop(extraData, false);
    }
    GTEST_LOG_(INFO) << "NotifyEventChangeTest011 end";
}

/**
 * @tc.name: StartSyncInnerTest001
 * @tc.desc: Verify StartSyncInner returns E_PERMISSION_DENIED when caller lacks permission.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, StartSyncInnerTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartSyncInnerTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int32_t ret = servicePtr_->StartSyncInner(static_cast<int32_t>(SyncMode::FORCE), "");
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StartSyncInnerTest001 failed";
    }
    GTEST_LOG_(INFO) << "StartSyncInnerTest001 end";
}

/**
 * @tc.name: StartSyncInnerTest002
 * @tc.desc: Verify StartSyncInner returns E_PERMISSION_SYSTEM when caller is not system app.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, StartSyncInnerTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartSyncInnerTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(false));
        int32_t ret = servicePtr_->StartSyncInner(static_cast<int32_t>(SyncMode::FORCE), "");
        EXPECT_EQ(ret, E_PERMISSION_SYSTEM);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StartSyncInnerTest002 failed";
    }
    GTEST_LOG_(INFO) << "StartSyncInnerTest002 end";
}

/**
 * @tc.name: StartSyncInnerTest003
 * @tc.desc: Verify StartSyncInner returns E_INVAL_ARG when type is below valid range.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, StartSyncInnerTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartSyncInnerTest003 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        int32_t ret = servicePtr_->StartSyncInner(-1, "");
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StartSyncInnerTest003 failed";
    }
    GTEST_LOG_(INFO) << "StartSyncInnerTest003 end";
}

/**
 * @tc.name: StartSyncInnerTest004
 * @tc.desc: Verify StartSyncInner returns E_INVAL_ARG when type is above valid range.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, StartSyncInnerTest004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartSyncInnerTest004 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        int32_t ret = servicePtr_->StartSyncInner(
            static_cast<int32_t>(SyncMode::FORCE_THM) + 1, "");
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StartSyncInnerTest004 failed";
    }
    GTEST_LOG_(INFO) << "StartSyncInnerTest004 end";
}

/**
 * @tc.name: StartSyncInnerTest005
 * @tc.desc: Verify StartSyncInner returns E_INVAL_ARG when GetCallerBundleName fails.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, StartSyncInnerTest005, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartSyncInnerTest005 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_INVAL_ARG));
        int32_t ret = servicePtr_->StartSyncInner(static_cast<int32_t>(SyncMode::NORMAL), "");
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StartSyncInnerTest005 failed";
    }
    GTEST_LOG_(INFO) << "StartSyncInnerTest005 end";
}

/**
 * @tc.name: StartSyncInnerTest006
 * @tc.desc: Verify StartSyncInner succeeds with NORMAL mode and empty bundleName.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, StartSyncInnerTest006, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartSyncInnerTest006 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));
        int32_t ret = servicePtr_->StartSyncInner(static_cast<int32_t>(SyncMode::NORMAL), "");
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StartSyncInnerTest006 failed";
    }
    GTEST_LOG_(INFO) << "StartSyncInnerTest006 end";
}

/**
 * @tc.name: StartSyncInnerTest007
 * @tc.desc: Verify StartSyncInner returns E_PERMISSION_DENIED for cross-bundle without manager permission.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, StartSyncInnerTest007, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartSyncInnerTest007 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_))
            .Times(2)
            .WillOnce(Return(true))
            .WillOnce(Return(false));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        int32_t ret = servicePtr_->StartSyncInner(static_cast<int32_t>(SyncMode::FORCE), "com.ohos.photos");
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StartSyncInnerTest007 failed";
    }
    GTEST_LOG_(INFO) << "StartSyncInnerTest007 end";
}

/**
 * @tc.name: StartSyncInnerTest008
 * @tc.desc: Verify StartSyncInner propagates TriggerStartSync error.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, StartSyncInnerTest008, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartSyncInnerTest008 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(2));
        int32_t ret = servicePtr_->StartSyncInner(static_cast<int32_t>(SyncMode::FORCE_THM), "");
        EXPECT_NE(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StartSyncInnerTest008 failed";
    }
    GTEST_LOG_(INFO) << "StartSyncInnerTest008 end";
}

/**
 * @tc.name: StartSyncInnerTest009
 * @tc.desc: Verify all three IPC values reach DataSyncManager as the corresponding SyncMode.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, StartSyncInnerTest009, TestSize.Level1)
{
    auto dataSyncManager = make_shared<NotifyEventDataSyncManagerMock>();
    auto service = sptr(new CloudSyncService(SA_ID));
    service->dataSyncManager_ = dataSyncManager;
    EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).Times(3).WillRepeatedly(Return(true));
    EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).Times(3).WillRepeatedly(Return(true));
    EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).Times(3)
        .WillRepeatedly(DoAll(SetArgReferee<0>(std::string("com.ohos.photos")), Return(E_OK)));
    EXPECT_CALL(*dfsuAccessToken_, GetUserId()).Times(3).WillRepeatedly(Return(100));

    for (auto mode : {SyncMode::NORMAL, SyncMode::FORCE, SyncMode::FORCE_THM}) {
        EXPECT_CALL(*dataSyncManager,
            TriggerStartSync("com.ohos.photos", 100, mode, SyncTriggerType::APP_TRIGGER, "", ""))
            .WillOnce(Return(E_OK));
        EXPECT_EQ(service->StartSyncInner(static_cast<int32_t>(mode), ""), E_OK);
    }
}

/**
 * @tc.name: StartFileSyncInnerTest001
 * @tc.desc: Verify StartFileSyncInner returns E_INVAL_ARG when GetCallerBundleName fails.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, StartFileSyncInnerTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartFileSyncInnerTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_INVAL_ARG));
        int32_t ret = servicePtr_->StartFileSyncInner(true, "");
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StartFileSyncInnerTest001 failed";
    }
    GTEST_LOG_(INFO) << "StartFileSyncInnerTest001 end";
}

/**
 * @tc.name: StartFileSyncInnerTest002
 * @tc.desc: Verify StartFileSyncInner succeeds with forceFlag true and empty bundleName.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, StartFileSyncInnerTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartFileSyncInnerTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));
        int32_t ret = servicePtr_->StartFileSyncInner(true, "");
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StartFileSyncInnerTest002 failed";
    }
    GTEST_LOG_(INFO) << "StartFileSyncInnerTest002 end";
}

/**
 * @tc.name: StartFileSyncInnerTest003
 * @tc.desc: Verify StartFileSyncInner returns E_PERMISSION_DENIED for cross-bundle without manager permission.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, StartFileSyncInnerTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "StartFileSyncInnerTest003 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_OK));
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int32_t ret = servicePtr_->StartFileSyncInner(false, "com.ohos.photos");
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "StartFileSyncInnerTest003 failed";
    }
    GTEST_LOG_(INFO) << "StartFileSyncInnerTest003 end";
}

/**
 * @tc.name: TriggerSyncInnerTest001
 * @tc.desc: Verify TriggerSyncInner returns E_PERMISSION_DENIED when caller lacks permission.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, TriggerSyncInnerTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerSyncInnerTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        int32_t ret = servicePtr_->TriggerSyncInner("com.ohos.photos", 100);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerSyncInnerTest001 failed";
    }
    GTEST_LOG_(INFO) << "TriggerSyncInnerTest001 end";
}

/**
 * @tc.name: TriggerSyncInnerTest002
 * @tc.desc: Verify TriggerSyncInner returns E_PERMISSION_SYSTEM when caller is not system app.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, TriggerSyncInnerTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerSyncInnerTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(false));
        int32_t ret = servicePtr_->TriggerSyncInner("com.ohos.photos", 100);
        EXPECT_EQ(ret, E_PERMISSION_SYSTEM);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerSyncInnerTest002 failed";
    }
    GTEST_LOG_(INFO) << "TriggerSyncInnerTest002 end";
}

/**
 * @tc.name: TriggerSyncInnerTest003
 * @tc.desc: Verify TriggerSyncInner returns E_INVAL_ARG when bundleName is empty.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, TriggerSyncInnerTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerSyncInnerTest003 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        int32_t ret = servicePtr_->TriggerSyncInner("", 100);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerSyncInnerTest003 failed";
    }
    GTEST_LOG_(INFO) << "TriggerSyncInnerTest003 end";
}

/**
 * @tc.name: TriggerSyncInnerTest004
 * @tc.desc: Verify TriggerSyncInner returns E_INVAL_ARG when userId is below MIN_USER_ID.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, TriggerSyncInnerTest004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerSyncInnerTest004 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        int32_t ret = servicePtr_->TriggerSyncInner("com.ohos.photos", 99);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerSyncInnerTest004 failed";
    }
    GTEST_LOG_(INFO) << "TriggerSyncInnerTest004 end";
}

/**
 * @tc.name: TriggerSyncInnerTest005
 * @tc.desc: Verify TriggerSyncInner succeeds with valid bundleName and userId.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, TriggerSyncInnerTest005, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerSyncInnerTest005 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        int32_t ret = servicePtr_->TriggerSyncInner("com.ohos.photos", 100);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerSyncInnerTest005 failed";
    }
    GTEST_LOG_(INFO) << "TriggerSyncInnerTest005 end";
}

/**
 * @tc.name: TriggerCloudCheckTest001
 * @tc.desc: Verify TriggerCloudCheck returns E_PERMISSION_DENIED when caller lacks permission.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, TriggerCloudCheckTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest001 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        const std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).Times(0);
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).Times(0);
        int32_t ret = servicePtr_->TriggerCloudCheck(100, bundleName);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerCloudCheckTest001 failed";
    }
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest001 end";
}

/**
 * @tc.name: TriggerCloudCheckTest002
 * @tc.desc: Verify TriggerCloudCheck returns E_INVAL_ARG when userId is below MIN_USER_ID.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, TriggerCloudCheckTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest002 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        const std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).Times(0);
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).Times(0);
        int32_t ret = servicePtr_->TriggerCloudCheck(99, bundleName);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerCloudCheckTest002 failed";
    }
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest002 end";
}

/**
 * @tc.name: TriggerCloudCheckTest003
 * @tc.desc: Verify TriggerCloudCheck returns E_INVAL_ARG when bundleName is empty.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, TriggerCloudCheckTest003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest003 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        const std::string bundleName = "";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).Times(0);
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).Times(0);
        int32_t ret = servicePtr_->TriggerCloudCheck(100, bundleName);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerCloudCheckTest003 failed";
    }
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest003 end";
}

/**
 * @tc.name: TriggerCloudCheckTest004
 * @tc.desc: Verify TriggerCloudCheck returns E_INVAL_ARG when caller user id mismatches.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, TriggerCloudCheckTest004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest004 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        const std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(200));
        int32_t ret = servicePtr_->TriggerCloudCheck(100, bundleName);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerCloudCheckTest004 failed";
    }
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest004 end";
}

/**
 * @tc.name: TriggerCloudCheckTest005
 * @tc.desc: Verify TriggerCloudCheck accepts the caller-provided bundleName with matched caller user id.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, TriggerCloudCheckTest005, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest005 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        const std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));
        int32_t ret = servicePtr_->TriggerCloudCheck(100, bundleName);
        EXPECT_EQ(ret, E_OK);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerCloudCheckTest005 failed";
    }
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest005 end";
}

/**
 * @tc.name: TriggerCloudCheckTest006
 * @tc.desc: Verify TriggerCloudCheck returns E_SA_LOAD_FAILED when the data sync manager is not initialized.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, TriggerCloudCheckTest006, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest006 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        const std::string bundleName = "com.ohos.photos";
        auto savedDataSyncManager = servicePtr_->dataSyncManager_;
        servicePtr_->dataSyncManager_ = nullptr;
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(100));
        int32_t ret = servicePtr_->TriggerCloudCheck(100, bundleName);
        servicePtr_->dataSyncManager_ = savedDataSyncManager;
        EXPECT_EQ(ret, E_SA_LOAD_FAILED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerCloudCheckTest006 failed";
    }
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest006 end";
}

/**
 * @tc.name: TriggerCloudCheckTest007
 * @tc.desc: Verify TriggerCloudCheck returns E_SERVICE_INNER_ERROR when the caller user id cannot be
 *           obtained.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, TriggerCloudCheckTest007, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest007 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        const std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(0));
        int32_t ret = servicePtr_->TriggerCloudCheck(100, bundleName);
        EXPECT_EQ(ret, E_SERVICE_INNER_ERROR);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerCloudCheckTest007 failed";
    }
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest007 end";
}

/**
 * @tc.name: TriggerCloudCheckTest008
 * @tc.desc: Verify TriggerCloudCheck rejects the request before touching caller info when the permission
 *           check fails.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, TriggerCloudCheckTest008, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest008 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        const std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(false));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).Times(0);
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).Times(0);
        int32_t ret = servicePtr_->TriggerCloudCheck(100, bundleName);
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerCloudCheckTest008 failed";
    }
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest008 end";
}

/**
 * @tc.name: TriggerCloudCheckTest009
 * @tc.desc: Verify TriggerCloudCheck returns E_INVAL_ARG when bundleName exceeds the maximum length.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, TriggerCloudCheckTest009, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest009 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        const std::string bundleName(MAX_BUNDLE_NAME_LEN + 1, 'a');
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).Times(0);
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).Times(0);
        int32_t ret = servicePtr_->TriggerCloudCheck(100, bundleName);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerCloudCheckTest009 failed";
    }
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest009 end";
}

/**
 * @tc.name: TriggerCloudCheckTest010
 * @tc.desc: Verify TriggerCloudCheck returns E_INVAL_ARG when caller bundle name cannot be obtained.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, TriggerCloudCheckTest010, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest010 start";
    try {
        const std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).WillOnce(Return(E_INVAL_ARG));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).Times(0);
        int32_t ret = servicePtr_->TriggerCloudCheck(100, bundleName);
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerCloudCheckTest010 failed";
    }
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest010 end";
}

/**
 * @tc.name: TriggerCloudCheckTest011
 * @tc.desc: Verify TriggerCloudCheck returns E_PERMISSION_SYSTEM when caller is not a system app.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, TriggerCloudCheckTest011, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest011 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        const std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(false));
        EXPECT_CALL(*dfsuAccessToken_, GetCallerBundleName(_)).Times(0);
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).Times(0);
        int32_t ret = servicePtr_->TriggerCloudCheck(100, bundleName);
        EXPECT_EQ(ret, E_PERMISSION_SYSTEM);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerCloudCheckTest011 failed";
    }
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest011 end";
}

/**
 * @tc.name: TriggerCloudCheckTest012
 * @tc.desc: Verify TriggerCloudCheck returns E_SERVICE_INNER_ERROR when the caller user id is below
 *           MIN_USER_ID.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, TriggerCloudCheckTest012, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest012 start";
    try {
        EXPECT_NE(servicePtr_, nullptr);
        const std::string bundleName = "com.ohos.photos";
        EXPECT_CALL(*dfsuAccessToken_, CheckCallerPermission(_)).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, IsSystemApp()).WillOnce(Return(true));
        EXPECT_CALL(*dfsuAccessToken_, GetUserId()).WillOnce(Return(50));
        int32_t ret = servicePtr_->TriggerCloudCheck(100, bundleName);
        EXPECT_EQ(ret, E_SERVICE_INNER_ERROR);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "TriggerCloudCheckTest012 failed";
    }
    GTEST_LOG_(INFO) << "TriggerCloudCheckTest012 end";
}

/**
 * @tc.name: HandleTriggerCloudCheckTest001
 * @tc.desc: Verify HandleTriggerCloudCheck rejects an empty bundleName.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, HandleTriggerCloudCheckTest001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "HandleTriggerCloudCheckTest001 start";
    try {
        int32_t ret = servicePtr_->HandleTriggerCloudCheck(100, "", "com.ohos.trigger");
        EXPECT_EQ(ret, E_INVAL_ARG);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "HandleTriggerCloudCheckTest001 failed";
    }
    GTEST_LOG_(INFO) << "HandleTriggerCloudCheckTest001 end";
}

/**
 * @tc.name: HandleTriggerCloudCheckTest002
 * @tc.desc: Verify HandleTriggerCloudCheck returns the failure code from TriggerCheck.
 * @tc.type: FUNC
 * @tc.require: NA
 */
HWTEST_F(CloudSyncServiceTest, HandleTriggerCloudCheckTest002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "HandleTriggerCloudCheckTest002 start";
    try {
        auto savedDataSyncManager = servicePtr_->dataSyncManager_;
        auto dataSyncManager = make_shared<NotifyEventDataSyncManagerMock>();
        servicePtr_->dataSyncManager_ = dataSyncManager;
        EXPECT_CALL(*dataSyncManager,
            TriggerStartSync("com.ohos.photos", 100, SyncMode::NORMAL,
                SyncTriggerType::MANUAL_TRIGGER, "", "com.ohos.trigger"))
            .WillOnce(Return(E_PERMISSION_DENIED));
        int32_t ret = servicePtr_->HandleTriggerCloudCheck(100, "com.ohos.photos", "com.ohos.trigger");
        servicePtr_->dataSyncManager_ = savedDataSyncManager;
        EXPECT_EQ(ret, E_PERMISSION_DENIED);
    } catch (...) {
        EXPECT_TRUE(false);
        GTEST_LOG_(INFO) << "HandleTriggerCloudCheckTest002 failed";
    }
    GTEST_LOG_(INFO) << "HandleTriggerCloudCheckTest002 end";
}
} // namespace Test
} // namespace FileManagement::CloudSync
} // namespace OHOS
