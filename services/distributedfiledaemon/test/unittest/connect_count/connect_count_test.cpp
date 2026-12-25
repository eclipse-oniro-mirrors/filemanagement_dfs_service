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

#include "connect_count/connect_count.h"

#include "gtest/gtest.h"
#include "gmock/gmock.h"
#include "ipc/i_file_dfs_listener.h"
#include "dfs_error.h"
#include "utils_directory.h"
#include "utils_log.h"

namespace OHOS {
namespace Storage {
namespace DistributedFile {
namespace Test {
using namespace testing;
using namespace testing::ext;
using namespace OHOS::FileManagement;

class MockFileDfsListener : public IFileDfsListener {
public:
    MOCK_METHOD4(OnStatus, void(const std::string &networkId, int32_t status, const std::string &path, int32_t type));
    MOCK_METHOD0(AsObject, sptr<IRemoteObject>());
};

class ConnectCountTest : public testing::Test {
public:
    static void SetUpTestCase(void);
    static void TearDownTestCase(void);
    void SetUp();
    void TearDown();

public:
    static inline uint32_t testCallingTokenId = 1234;
    static inline std::string testNetworkId = "testNetworkId";
    static inline sptr<IFileDfsListener> testListener = nullptr;

    const int32_t ON_STATUS_OFFLINE = 13900046;
};

void ConnectCountTest::SetUpTestCase(void)
{
    GTEST_LOG_(INFO) << "ConnectCountTest SetUpTestCase";
    testListener = new MockFileDfsListener();  // Use Mock class
}

void ConnectCountTest::TearDownTestCase(void)
{
    GTEST_LOG_(INFO) << "ConnectCountTest TearDownTestCase";
    testListener = nullptr;
}

void ConnectCountTest::SetUp(void)
{
    GTEST_LOG_(INFO) << "SetUp";
}

void ConnectCountTest::TearDown(void)
{
    GTEST_LOG_(INFO) << "TearDown";
    ConnectCount::GetInstance().RemoveAllConnect();
}

/**
 * @tc.name: ConnectCountTest_GetInstance_001
 * @tc.desc: Verify GetInstance returns the same instance.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(ConnectCountTest, GetInstance_001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetInstance_001 start";
    auto &instance1 = ConnectCount::GetInstance();
    auto &instance2 = ConnectCount::GetInstance();
    EXPECT_EQ(&instance1, &instance2);  // Verify singleton instance
    GTEST_LOG_(INFO) << "GetInstance_001 end";
}

/**
 * @tc.name: ConnectCountTest_AddConnect_001
 * @tc.desc: Verify AddConnect adds a new connection.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(ConnectCountTest, AddConnect_001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "AddConnect_001 start";
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, testNetworkId, testListener);
    EXPECT_TRUE(ConnectCount::GetInstance().CheckCount(testNetworkId));  // Verify connection is added
    GTEST_LOG_(INFO) << "AddConnect_001 end";
}

/**
 * @tc.name: ConnectCountTest_AddConnect_002
 * @tc.desc: Verify AddConnect increments the count for existing connection.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(ConnectCountTest, AddConnect_002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "AddConnect_002 start";
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, testNetworkId, testListener);
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, testNetworkId, testListener);
    auto networkIds = ConnectCount::GetInstance().GetNetworkIds(testCallingTokenId);
    EXPECT_EQ(networkIds.size(), 1);  // Verify only one networkId is added (count increased)
    GTEST_LOG_(INFO) << "AddConnect_002 end";
}

/**
 * @tc.name: ConnectCountTest_AddConnect_003
 * @tc.desc: Verify AddConnect adds multiple connections with different networkIds.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(ConnectCountTest, AddConnect_003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "AddConnect_003 start";
    std::string networkId1 = "network1";
    std::string networkId2 = "network2";
    
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, networkId1, testListener);
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, networkId2, testListener);
    
    auto networkIds = ConnectCount::GetInstance().GetNetworkIds(testCallingTokenId);
    EXPECT_EQ(networkIds.size(), 2);  // Verify both networkIds are added
    
    EXPECT_TRUE(ConnectCount::GetInstance().CheckCount(networkId1));
    EXPECT_TRUE(ConnectCount::GetInstance().CheckCount(networkId2));
    GTEST_LOG_(INFO) << "AddConnect_003 end";
}

/**
 * @tc.name: ConnectCountTest_RemoveConnect_001
 * @tc.desc: Verify RemoveConnect removes a connection by callingTokenId.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(ConnectCountTest, RemoveConnect_001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RemoveConnect_001 start";
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, testNetworkId, testListener);
    auto networkIds = ConnectCount::GetInstance().RemoveConnect(testCallingTokenId);
    EXPECT_EQ(networkIds.size(), 1);  // Verify networkId is returned
    EXPECT_FALSE(ConnectCount::GetInstance().CheckCount(testNetworkId));  // Verify connection is removed
    GTEST_LOG_(INFO) << "RemoveConnect_001 end";
}

/**
 * @tc.name: ConnectCountTest_RemoveConnect_002
 * @tc.desc: Verify RemoveConnect removes a connection by networkId.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(ConnectCountTest, RemoveConnect_002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RemoveConnect_002 start";
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, testNetworkId, testListener);
    ConnectCount::GetInstance().RemoveConnect(testNetworkId);
    EXPECT_FALSE(ConnectCount::GetInstance().CheckCount(testNetworkId));  // Verify connection is removed
    GTEST_LOG_(INFO) << "RemoveConnect_002 end";
}

/**
 * @tc.name: ConnectCountTest_RemoveConnect_003
 * @tc.desc: Verify RemoveConnect removes a connection by callingTokenId and networkId.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(ConnectCountTest, RemoveConnect_003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RemoveConnect_003 start";
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, testNetworkId, testListener);
    ConnectCount::GetInstance().RemoveConnect(testCallingTokenId, testNetworkId);
    EXPECT_FALSE(ConnectCount::GetInstance().CheckCount(testNetworkId));  // Verify connection is removed
    GTEST_LOG_(INFO) << "RemoveConnect_003 end";
}

/**
 * @tc.name: ConnectCountTest_RemoveConnect_004
 * @tc.desc: Verify one disconnect removes the connection even when connectDfs was called
 *           several times (the "multiple connects, one disconnect disconnects" business rule).
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(ConnectCountTest, RemoveConnect_004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RemoveConnect_004 start";
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, testNetworkId, testListener);
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, testNetworkId, testListener);
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, testNetworkId, testListener);
    EXPECT_TRUE(ConnectCount::GetInstance().CheckCount(testNetworkId));

    ConnectCount::GetInstance().RemoveConnect(testCallingTokenId, testNetworkId);
    EXPECT_FALSE(ConnectCount::GetInstance().CheckCount(testNetworkId));
    GTEST_LOG_(INFO) << "RemoveConnect_004 end";
}

/**
 * @tc.name: ConnectCountTest_RemoveAllConnect_001
 * @tc.desc: Verify RemoveAllConnect removes all connections.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(ConnectCountTest, RemoveAllConnect_001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RemoveAllConnect_001 start";
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, testNetworkId, testListener);
    ConnectCount::GetInstance().RemoveAllConnect();
    EXPECT_FALSE(ConnectCount::GetInstance().CheckCount(testNetworkId));  // Verify all connections are removed
    GTEST_LOG_(INFO) << "RemoveAllConnect_001 end";
}

/**
 * @tc.name: ConnectCountTest_FindCallingTokenIdForListerner_001
 * @tc.desc: Verify FindCallingTokenIdForListerner finds the correct callingTokenId.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(ConnectCountTest, FindCallingTokenIdForListerner_001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "FindCallingTokenIdForListerner_001 start";
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, testNetworkId, testListener);
    uint32_t foundCallingTokenId = 0;
    int32_t ret =
        ConnectCount::GetInstance().FindCallingTokenIdForListerner(testListener->AsObject(), foundCallingTokenId);
    EXPECT_EQ(ret, FileManagement::E_OK);  // Verify success
    EXPECT_EQ(foundCallingTokenId, testCallingTokenId);  // Verify correct tokenId is found
    GTEST_LOG_(INFO) << "FindCallingTokenIdForListerner_001 end";
}

/**
 * @tc.name: ConnectCountTest_FindCallingTokenIdForListerner_002
 * @tc.desc: Verify FindCallingTokenIdForListerner returns error for invalid listener.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(ConnectCountTest, FindCallingTokenIdForListerner_002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "FindCallingTokenIdForListerner_002 start";
    sptr<IRemoteObject> invalidListener = nullptr;
    uint32_t foundCallingTokenId = 0;
    int32_t ret = ConnectCount::GetInstance().FindCallingTokenIdForListerner(invalidListener, foundCallingTokenId);
    EXPECT_EQ(ret, FileManagement::ERR_BAD_VALUE);  // Verify error is returned
    GTEST_LOG_(INFO) << "FindCallingTokenIdForListerner_002 end";
}

/**
 * @tc.name: ConnectCountTest_FileConnectMethods_001
 * @tc.desc: Verify AddFileConnect and RmFileConnect work correctly.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(ConnectCountTest, FileConnectMethods_001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "FileConnectMethods_001 start";
    
    std::string instanceId = "testInstanceId";
    
    // Add file connect
    ConnectCount::GetInstance().AddFileConnect(instanceId, testListener);
    
    // Remove file connect
    bool result = ConnectCount::GetInstance().RmFileConnect(instanceId);
    EXPECT_TRUE(result);
    
    GTEST_LOG_(INFO) << "FileConnectMethods_001 end";
}

/**
 * @tc.name: ConnectCountTest_GetNetworkIds_001
 * @tc.desc: Verify GetNetworkIds returns correct network IDs.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(ConnectCountTest, GetNetworkIds_001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "GetNetworkIds_001 start";
    
    std::string networkId1 = "network1";
    std::string networkId2 = "network2";
    
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, networkId1, testListener);
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, networkId2, testListener);
    
    auto networkIds = ConnectCount::GetInstance().GetNetworkIds(testCallingTokenId);
    EXPECT_EQ(networkIds.size(), 2);
    
    // Verify both network IDs are in the result
    EXPECT_TRUE(std::find(networkIds.begin(), networkIds.end(), networkId1) != networkIds.end());
    EXPECT_TRUE(std::find(networkIds.begin(), networkIds.end(), networkId2) != networkIds.end());
    
    GTEST_LOG_(INFO) << "GetNetworkIds_001 end";
}

/**
 * @tc.name: ConnectCountTest_CheckCount_001
 * @tc.desc: Verify CheckCount returns correct status.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(ConnectCountTest, CheckCount_001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "CheckCount_001 start";
    
    // Initially should return false
    EXPECT_FALSE(ConnectCount::GetInstance().CheckCount(testNetworkId));
    
    // After adding connection, should return true
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, testNetworkId, testListener);
    EXPECT_TRUE(ConnectCount::GetInstance().CheckCount(testNetworkId));
    
    // After removing connection, should return false
    ConnectCount::GetInstance().RemoveConnect(testCallingTokenId, testNetworkId);
    EXPECT_FALSE(ConnectCount::GetInstance().CheckCount(testNetworkId));
    
    GTEST_LOG_(INFO) << "CheckCount_001 end";
}

/**
 * @tc.name: ConnectCountTest_RemoveAllConnect_002
 * @tc.desc: Verify RemoveAllConnect handles nullptr listener gracefully.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(ConnectCountTest, RemoveAllConnect_002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RemoveAllConnect_002 start";
    
    // Add connection with nullptr listener
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, testNetworkId, nullptr);
    
    // Verify connection exists
    EXPECT_TRUE(ConnectCount::GetInstance().CheckCount(testNetworkId));
    
    // Remove all connections (should not crash even with nullptr listener)
    ConnectCount::GetInstance().RemoveAllConnect();
    
    // Verify all connections are removed
    EXPECT_FALSE(ConnectCount::GetInstance().CheckCount(testNetworkId));
    
    GTEST_LOG_(INFO) << "RemoveAllConnect_002 end";
}

/**
 * @tc.name: ConnectCountTest_AddFileConnect_002
 * @tc.desc: Verify AddFileConnect replaces existing listener.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(ConnectCountTest, AddFileConnect_002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "AddFileConnect_002 start";
    
    std::string instanceId = "testInstanceId";
    sptr<IFileDfsListener> listener1 = new MockFileDfsListener();
    sptr<IFileDfsListener> listener2 = new MockFileDfsListener();
    
    // Add file connect with first listener
    ConnectCount::GetInstance().AddFileConnect(instanceId, listener1);
    
    // Add file connect with same instanceId and different listener (should replace)
    ConnectCount::GetInstance().AddFileConnect(instanceId, listener2);
    
    // Remove file connect (should succeed)
    bool result = ConnectCount::GetInstance().RmFileConnect(instanceId);
    EXPECT_TRUE(result);
    
    GTEST_LOG_(INFO) << "AddFileConnect_002 end";
}

/**
 * @tc.name: ConnectCountTest_RmFileConnect_002
 * @tc.desc: Verify RmFileConnect returns false for non-existent instanceId.
 * @tc.type: FUNC
 * @tc.require: I7TDJK
 */
HWTEST_F(ConnectCountTest, RmFileConnect_002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RmFileConnect_002 start";
    
    std::string nonExistentInstanceId = "nonExistentInstanceId";
    
    // Try to remove non-existent file connect
    bool result = ConnectCount::GetInstance().RmFileConnect(nonExistentInstanceId);
    EXPECT_FALSE(result);
    
    GTEST_LOG_(INFO) << "RmFileConnect_002 end";
}

/**
 * @tc.name: ConnectCountTest_RemoveConnectByNetworkId_001
 * @tc.desc: Verify RemoveConnectByNetworkId erases matching entry and notifies offline.
 * @tc.type: FUNC
 * @tc.require: I9JXPR
 */
HWTEST_F(ConnectCountTest, RemoveConnectByNetworkId_001, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RemoveConnectByNetworkId_001 start";
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, testNetworkId, testListener);
    EXPECT_TRUE(ConnectCount::GetInstance().CheckCount(testNetworkId));

    EXPECT_CALL(*static_cast<MockFileDfsListener *>(testListener.GetRefPtr()),
                OnStatus(testNetworkId, ON_STATUS_OFFLINE, _, _)).Times(1);
    ConnectCount::GetInstance().RemoveConnectByNetworkId(testNetworkId);

    EXPECT_FALSE(ConnectCount::GetInstance().CheckCount(testNetworkId));
    GTEST_LOG_(INFO) << "RemoveConnectByNetworkId_001 end";
}

/**
 * @tc.name: ConnectCountTest_RemoveConnectByNetworkId_002
 * @tc.desc: Verify RemoveConnectByNetworkId is no-op when no matching networkId.
 * @tc.type: FUNC
 * @tc.require: I9JXPR
 */
HWTEST_F(ConnectCountTest, RemoveConnectByNetworkId_002, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RemoveConnectByNetworkId_002 start";
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, testNetworkId, testListener);
    EXPECT_CALL(*static_cast<MockFileDfsListener *>(testListener.GetRefPtr()),
                OnStatus(_, _, _, _)).Times(0);
    ConnectCount::GetInstance().RemoveConnectByNetworkId("non-existent-network-id");
    EXPECT_TRUE(ConnectCount::GetInstance().CheckCount(testNetworkId));
    /* 静默清理本用例残留条目，避免 TearDown 的 RemoveAllConnect 触发 OnStatus 违反 Times(0) */
    ConnectCount::GetInstance().RemoveConnect(testCallingTokenId, testNetworkId);
    GTEST_LOG_(INFO) << "RemoveConnectByNetworkId_002 end";
}

/**
 * @tc.name: ConnectCountTest_RemoveConnectByNetworkId_003
 * @tc.desc: Verify RemoveConnectByNetworkId skips nullptr listener but still erases.
 * @tc.type: FUNC
 * @tc.require: I9JXPR
 */
HWTEST_F(ConnectCountTest, RemoveConnectByNetworkId_003, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RemoveConnectByNetworkId_003 start";
    ConnectCount::GetInstance().AddConnect(testCallingTokenId, testNetworkId, nullptr);
    EXPECT_TRUE(ConnectCount::GetInstance().CheckCount(testNetworkId));
    ConnectCount::GetInstance().RemoveConnectByNetworkId(testNetworkId);
    EXPECT_FALSE(ConnectCount::GetInstance().CheckCount(testNetworkId));
    GTEST_LOG_(INFO) << "RemoveConnectByNetworkId_003 end";
}

/**
 * @tc.name: ConnectCountTest_RemoveConnectByNetworkId_004
 * @tc.desc: Verify RemoveConnectByNetworkId erases all matching entries (multi-match) and notifies each.
 * @tc.type: FUNC
 * @tc.require: I9JXPR
 */
HWTEST_F(ConnectCountTest, RemoveConnectByNetworkId_004, TestSize.Level1)
{
    GTEST_LOG_(INFO) << "RemoveConnectByNetworkId_004 start";
    const uint32_t tokenA = 2001;
    const uint32_t tokenB = 2002;
    sptr<MockFileDfsListener> listenerA = new (std::nothrow) MockFileDfsListener();
    sptr<MockFileDfsListener> listenerB = new (std::nothrow) MockFileDfsListener();
    ASSERT_TRUE(listenerA != nullptr && listenerB != nullptr);

    ConnectCount::GetInstance().AddConnect(tokenA, testNetworkId, listenerA);
    ConnectCount::GetInstance().AddConnect(tokenB, testNetworkId, listenerB);
    ConnectCount::GetInstance().AddConnect(tokenA, "other-network-id", listenerA);
    EXPECT_TRUE(ConnectCount::GetInstance().CheckCount(testNetworkId));

    EXPECT_CALL(*static_cast<MockFileDfsListener *>(listenerA.GetRefPtr()),
                OnStatus(testNetworkId, ON_STATUS_OFFLINE, _, _)).Times(1);
    EXPECT_CALL(*static_cast<MockFileDfsListener *>(listenerB.GetRefPtr()),
                OnStatus(testNetworkId, ON_STATUS_OFFLINE, _, _)).Times(1);
    ConnectCount::GetInstance().RemoveConnectByNetworkId(testNetworkId);

    EXPECT_FALSE(ConnectCount::GetInstance().CheckCount(testNetworkId));
    EXPECT_TRUE(ConnectCount::GetInstance().CheckCount("other-network-id"));
    ConnectCount::GetInstance().RemoveConnect(tokenA, "other-network-id");
    GTEST_LOG_(INFO) << "RemoveConnectByNetworkId_004 end";
}
} // namespace Test
} // namespace DistributedFile
} // namespace Storage
} // namespace OHOS