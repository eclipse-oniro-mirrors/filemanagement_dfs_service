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

#include "channel_manager.h"
#include "control_cmd_parser.h"
#include "device_manager.h"
#include "device_manager_impl_mock.h"
#include "dfs_error.h"
#include "system_notifier.h"
#include "utils_log.h"


#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace OHOS {
bool LoadStringFromFile(const std::string &filePath, std::string &content)
{
    return true;
}
} // namespace OHOS

namespace OHOS {
namespace Storage {
namespace DistributedFile {

int32_t ChannelManager::SendRequest(const std::string &networkId,
                                    ControlCmd &request,
                                    ControlCmd &response,
                                    bool needResponse)
{
    return OHOS::FileManagement::ERR_OK;
}

int32_t ChannelManager::NotifyClient(const std::string &networkId, const ControlCmd &request)
{
    return OHOS::FileManagement::ERR_OK;
}

namespace Test {
using namespace testing;
using namespace testing::ext;
using OHOS::FileManagement::ERR_BAD_VALUE;
using OHOS::FileManagement::ERR_OK;

class SystemNotifierTest : public testing::Test {
public:
    static void SetUpTestCase(void);
    static void TearDownTestCase(void);
    void SetUp();
    void TearDown();

public:
    static inline std::string testNetworkId = "test-network-id";
    static inline int32_t testNotificationId = 1001;
    static inline std::shared_ptr<DeviceManagerImplMock> deviceManagerImplMock_ = nullptr;
};

void SystemNotifierTest::SetUpTestCase(void)
{
    GTEST_LOG_(INFO) << "SystemNotifierTest SetUpTestCase";
}

void SystemNotifierTest::TearDownTestCase(void)
{
    GTEST_LOG_(INFO) << "SystemNotifierTest TearDownTestCase";
}

void SystemNotifierTest::SetUp(void)
{
    GTEST_LOG_(INFO) << "SetUp";
    deviceManagerImplMock_ = std::make_shared<DeviceManagerImplMock>();
    DfsDeviceManagerImpl::dfsDeviceManagerImpl = deviceManagerImplMock_;
}

void SystemNotifierTest::TearDown(void)
{
    GTEST_LOG_(INFO) << "TearDown";
    deviceManagerImplMock_ = nullptr;
    DfsDeviceManagerImpl::dfsDeviceManagerImpl = nullptr;
}

/**
 * @tc.name: SystemNotifierTest_CreateNotification_001
 * @tc.desc: Verify CreateNotification creates notification successfully.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(SystemNotifierTest, CreateNotification_001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "CreateNotification_001 start";

    auto &notifier = SystemNotifier::GetInstance();
    int32_t ret = notifier.CreateNotification(testNetworkId);
    EXPECT_EQ(ret, ERR_OK);

    int32_t ret2 = notifier.CreateNotification(testNetworkId);
    EXPECT_EQ(ret2, ERR_OK);
    notifier.notificationMap_.clear();

    GTEST_LOG_(INFO) << "CreateNotification_001 end";
}

/**
 * @tc.name: SystemNotifierTest_CancelNotifyByNetworkId_001
 * @tc.desc: Verify CancelNotifyByNetworkId cancels notification successfully.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(SystemNotifierTest, CancelNotifyByNetworkId_001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "CancelNotifyByNetworkId_001 start";

    auto &notifier = SystemNotifier::GetInstance();
    notifier.CreateNotification(testNetworkId);

    int32_t ret = notifier.DestroyNotifyByNetworkId(testNetworkId);
    EXPECT_EQ(ret, ERR_OK);

    GTEST_LOG_(INFO) << "CancelNotifyByNetworkId_001 end";
}

/**
 * @tc.name: SystemNotifierTest_CancelNotifyByNetworkId_002
 * @tc.desc: Verify CancelNotifyByNetworkId handles non-existent networkId.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(SystemNotifierTest, CancelNotifyByNetworkId_002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "CancelNotifyByNetworkId_002 start";

    auto &notifier = SystemNotifier::GetInstance();
    int32_t ret = notifier.DestroyNotifyByNetworkId("non-existent-network-id");
    EXPECT_EQ(ret, ERR_BAD_VALUE);

    GTEST_LOG_(INFO) << "CancelNotifyByNetworkId_002 end";
}

/**
 * @tc.name: SystemNotifierTest_NotificationLifecycle_001
 * @tc.desc: Verify complete notification lifecycle.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(SystemNotifierTest, NotificationLifecycle_001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "NotificationLifecycle_001 start";

    auto &notifier = SystemNotifier::GetInstance();
    int32_t ret = notifier.CreateNotification(testNetworkId);
    EXPECT_EQ(ret, ERR_OK);

    ret = notifier.DestroyNotifyByNetworkId(testNetworkId);
    EXPECT_EQ(ret, ERR_OK);

    GTEST_LOG_(INFO) << "NotificationLifecycle_001 end";
}

/**
 * @tc.name: SystemNotifierTest_MultipleNotifications_001
 * @tc.desc: Verify handling of multiple notifications.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(SystemNotifierTest, MultipleNotifications_001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "MultipleNotifications_001 start";

    std::string networkId1 = "network-id-1";
    std::string networkId2 = "network-id-2";

    auto &notifier = SystemNotifier::GetInstance();
    int32_t ret = notifier.CreateNotification(networkId1);
    EXPECT_EQ(ret, ERR_OK);
    ret = notifier.CreateNotification(networkId2);
    EXPECT_EQ(ret, ERR_OK);

    ret = notifier.DestroyNotifyByNetworkId(networkId2);
    EXPECT_EQ(ret, ERR_OK);
    ret = notifier.DestroyNotifyByNetworkId(networkId1);
    EXPECT_EQ(ret, ERR_OK);

    GTEST_LOG_(INFO) << "MultipleNotifications_001 end";
}

/**
 * @tc.name: SystemNotifierTest_CreateNotification_EmptyNetworkId_001
 * @tc.desc: Verify CreateNotification rejects empty networkId.
 * @tc.type: FUNC
 * @tc.require: I9JXPR
 */
HWTEST_F(SystemNotifierTest, CreateNotification_EmptyNetworkId_001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "CreateNotification_EmptyNetworkId_001 start";
    auto &notifier = SystemNotifier::GetInstance();
    int32_t ret = notifier.CreateNotification("");
    EXPECT_EQ(ret, ERR_BAD_VALUE);
    EXPECT_EQ(notifier.notificationMap_.find(""), notifier.notificationMap_.end());
    GTEST_LOG_(INFO) << "CreateNotification_EmptyNetworkId_001 end";
}

/**
 * @tc.name: SystemNotifierTest_HasOtherConnectedPeer_001
 * @tc.desc: Verify HasOtherConnectedPeer returns false on empty map.
 * @tc.type: FUNC
 * @tc.require: I9JXPR
 */
HWTEST_F(SystemNotifierTest, HasOtherConnectedPeer_001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "HasOtherConnectedPeer_001 start";
    auto &notifier = SystemNotifier::GetInstance();
    notifier.notificationMap_.clear();
    EXPECT_FALSE(notifier.HasOtherConnectedPeer(testNetworkId));
    GTEST_LOG_(INFO) << "HasOtherConnectedPeer_001 end";
}

/**
 * @tc.name: SystemNotifierTest_HasOtherConnectedPeer_002
 * @tc.desc: Verify HasOtherConnectedPeer returns false when only self connected.
 * @tc.type: FUNC
 * @tc.require: I9JXPR
 */
HWTEST_F(SystemNotifierTest, HasOtherConnectedPeer_002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "HasOtherConnectedPeer_002 start";
    auto &notifier = SystemNotifier::GetInstance();
    notifier.notificationMap_.clear();
    notifier.notificationMap_[testNetworkId] = 1;
    EXPECT_FALSE(notifier.HasOtherConnectedPeer(testNetworkId));
    notifier.notificationMap_.clear();
    GTEST_LOG_(INFO) << "HasOtherConnectedPeer_002 end";
}

/**
 * @tc.name: SystemNotifierTest_HasOtherConnectedPeer_003
 * @tc.desc: Verify HasOtherConnectedPeer returns true when another peer exists.
 * @tc.type: FUNC
 * @tc.require: I9JXPR
 */
HWTEST_F(SystemNotifierTest, HasOtherConnectedPeer_003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "HasOtherConnectedPeer_003 start";
    auto &notifier = SystemNotifier::GetInstance();
    notifier.notificationMap_.clear();
    notifier.notificationMap_[testNetworkId] = 1;
    notifier.notificationMap_["other-peer-network-id"] = 2;
    EXPECT_TRUE(notifier.HasOtherConnectedPeer(testNetworkId));
    notifier.notificationMap_.clear();
    GTEST_LOG_(INFO) << "HasOtherConnectedPeer_003 end";
}

/**
 * @tc.name: SystemNotifierTest_HasOtherConnectedPeer_004
 * @tc.desc: Verify HasOtherConnectedPeer skips empty key and self.
 * @tc.type: FUNC
 * @tc.require: I9JXPR
 */
HWTEST_F(SystemNotifierTest, HasOtherConnectedPeer_004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "HasOtherConnectedPeer_004 start";
    auto &notifier = SystemNotifier::GetInstance();
    notifier.notificationMap_.clear();
    notifier.notificationMap_[testNetworkId] = 1;
    notifier.notificationMap_[""] = 2;
    EXPECT_FALSE(notifier.HasOtherConnectedPeer(testNetworkId));
    notifier.notificationMap_.clear();
    GTEST_LOG_(INFO) << "HasOtherConnectedPeer_004 end";
}

} // namespace Test
} // namespace DistributedFile
} // namespace Storage
} // namespace OHOS