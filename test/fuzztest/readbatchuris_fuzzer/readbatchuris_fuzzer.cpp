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
#include "readbatchuris_fuzzer.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <fuzzer/FuzzedDataProvider.h>

#include "copy/ipc_wrapper.h"
#include "dfs_error.h"
#include "ipc_skeleton.h"
#include "message_option.h"
#include "message_parcel.h"
#include "securec.h"
#include "utils_log.h"

namespace OHOS {
constexpr pid_t APPUID = 1009;
constexpr size_t MAX_PARCEL_CAPACITY = 128 * 1024 * 1024;
constexpr size_t MAX_SAMPLE_COUNT = 8;

constexpr uint8_t MODE_RAW_DATA = 0;
constexpr uint8_t MODE_BUFFER = 1;
constexpr uint8_t MODE_NO_DATA = 2;
constexpr uint8_t MODE_VALID_PARCEL = 3;
constexpr uint8_t MODE_COUNT = 4;

#ifdef CONFIG_IPC_SINGLE
using namespace IPC_SINGLE;
#endif
pid_t IPCSkeleton::GetCallingAppUid()
{
    return APPUID;
}

pid_t IPCSkeleton::GetDCallingUid()
{
    return APPUID;
}
} // namespace OHOS

namespace OHOS {
using namespace OHOS::Storage::DistributedFile;

void ReadBatchUrisFuzzTest(const uint8_t *data, size_t size)
{
    if (data == nullptr || size < sizeof(uint32_t) + sizeof(int32_t) + 1) {
        return;
    }
    FuzzedDataProvider provider(data, size);

    // Outer size field read by ReadBatchUris (uint32)
    uint32_t uriSize = provider.ConsumeIntegral<uint32_t>();
    // Inner rawSize field read by ReadBatchUriByRawData (int32)
    int32_t rawSize = provider.ConsumeIntegral<int32_t>();
    // Mode decides how the raw data section is populated
    uint8_t mode = provider.ConsumeIntegral<uint8_t>();
    std::vector<uint8_t> rawBytes = provider.ConsumeRemainingBytes<uint8_t>();

    MessageParcel parcel;
    parcel.SetMaxCapacity(MAX_PARCEL_CAPACITY);
    parcel.WriteUint32(uriSize);
    parcel.WriteInt32(rawSize);

    if (rawSize > 0) {
        size_t writeLen = static_cast<size_t>(rawSize);
        if (writeLen > rawBytes.size()) {
            writeLen = rawBytes.size();
        }
        switch (mode % MODE_COUNT) {
            case MODE_RAW_DATA:
                // WriteRawData → ReadRawData returns non-null pointer to
                // arbitrary bytes → ParseFrom fails → covers lines 109-110
                if (writeLen > 0) {
                    parcel.WriteRawData(rawBytes.data(), writeLen);
                }
                break;
            case MODE_BUFFER:
                // WriteBuffer → ReadRawData likely returns null (wrong section)
                // → GetData fails at null-data check (lines 70-72)
                if (writeLen > 0) {
                    parcel.WriteBuffer(rawBytes.data(), writeLen);
                }
                break;
            case MODE_NO_DATA:
                // No raw data written → ReadRawData returns null
                break;
            case MODE_VALID_PARCEL: {
                // Write a valid parcel as raw data → ParseFrom succeeds
                // → ReadStringVector runs → may match uriSize or not
                MessageParcel tmp;
                std::vector<std::string> sample;
                for (size_t i = 0; i < rawBytes.size() % MAX_SAMPLE_COUNT; i++) {
                    sample.emplace_back(std::to_string(i));
                }
                tmp.WriteStringVector(sample);
                parcel.WriteRawData(reinterpret_cast<const void *>(tmp.GetData()), tmp.GetDataSize());
                break;
            }
            default:
                break;
        }
    }
    parcel.RewindRead(0);

    std::vector<std::string> uriVec;
    (void)IpcWrapper::ReadBatchUris(parcel, uriVec);
}
} // namespace OHOS

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    OHOS::ReadBatchUrisFuzzTest(data, size);
    return 0;
}
