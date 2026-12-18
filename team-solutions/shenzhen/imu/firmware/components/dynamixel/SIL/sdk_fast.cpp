/// @file sdk_fast.cpp
/// @brief Run actual ROBOTIS C++ Fast Read SDK classes against the C component.

#include "protocol2_packet_handler.h"
#include "group_fast_sync_read.h"
#include "group_fast_bulk_read.h"
#include "group_sync_write.h"
#include "group_bulk_write.h"
#include <cstdio>
#include <cstdint>
#include <vector>

extern "C" {
int sdk_bus_init(uint32_t chunk);
uint32_t sdk_bus_write(const uint8_t *data, uint32_t len);
void sdk_bus_step(uint32_t elapsed);
uint32_t sdk_bus_read(uint8_t *data, uint32_t len);
void sdk_bus_clear(void);
uint32_t sdk_bus_counter(uint32_t field);
int sdk_bus_set(uint8_t id, uint16_t address, uint8_t value);
int sdk_bus_get(uint8_t id, uint16_t address);
}

/// @brief Byte transport only; protocol construction and parsing are official SDK code.
class FixturePort final : public dynamixel::PortHandler
{
    uint32_t deadline_ = 0;
    int baud_ = 1000000;
    char name_[8] = "fixture";
public:
    bool capture_only = false;
    std::vector<uint8_t> last_write;
    /// @brief Initialize the SDK transport's busy flag.
    FixturePort() { is_using_ = false; }
    /// @brief Open the already initialized in-memory transport.
    /// @return Always true.
    bool openPort() override { is_using_ = false; return true; }
    /// @brief Release the SDK transport busy flag.
    void closePort() override { is_using_ = false; }
    /// @brief Clear queued controller receive bytes.
    void clearPort() override { sdk_bus_clear(); }
    /// @brief Retain the fixed fixture name.
    /// @param name [in] Unused physical port name.
    void setPortName(const char *name) override { name_[0] = name ? 'f' : 'F'; }
    /// @brief Return this fixture's static name.
    /// @return Mutable name bytes owned for the port lifetime.
    char *getPortName() override { return name_; }
    /// @brief Record the SDK's selected baud rate.
    /// @param baud [in] Desired baud rate.
    /// @return True for positive baud rates.
    bool setBaudRate(int baud) override { baud_ = baud; return baud > 0; }
    /// @brief Return the selected baud rate.
    /// @return Baud rate in bits per second.
    int getBaudRate() override { return baud_; }
    /// @brief Query controller receive bytes without protocol interpretation.
    /// @return Number of queued bytes.
    int getBytesAvailable() override { return static_cast<int>(sdk_bus_counter(0)); }
    /// @brief Let the devices run, then copy physical response bytes.
    /// @param packet [out] SDK-owned response buffer.
    /// @param length [in] Maximum bytes requested by the SDK parser.
    /// @return Number of physical bytes copied.
    int readPort(uint8_t *packet, int length) override
    {
        sdk_bus_step(1);
        return static_cast<int>(sdk_bus_read(packet, static_cast<uint32_t>(length)));
    }
    /// @brief Deliver the SDK's instruction packet unchanged.
    /// @param packet [in] SDK-owned instruction bytes.
    /// @param length [in] Physical instruction length.
    /// @return Number of bytes delivered.
    int writePort(uint8_t *packet, int length) override
    {
        last_write.assign(packet, packet + length);
        if (capture_only)
        {
            return length;
        }
        return static_cast<int>(sdk_bus_write(packet, static_cast<uint32_t>(length)));
    }
    /// @brief Start a deterministic packet deadline from an expected byte count.
    /// @param length [in] Expected bytes, converted using 8N1 at one megabit/s.
    void setPacketTimeout(uint16_t length) override
    {
        deadline_ = sdk_bus_counter(1) + static_cast<uint32_t>(length) * 10U + 10000U;
    }
    /// @brief Start a deterministic packet deadline from milliseconds.
    /// @param milliseconds [in] Requested timeout duration.
    void setPacketTimeout(double milliseconds) override
    {
        deadline_ = sdk_bus_counter(1) + static_cast<uint32_t>(milliseconds * 1000.0);
    }
    /// @brief Query expiration after the SDK has polled available bytes.
    /// @return True after the configured packet deadline.
    bool isPacketTimeout() override { return sdk_bus_counter(1) >= deadline_; }
};

#define SDK_CHECK(condition, text) do { if (!(condition)) { \
    std::printf("FAIL actual C++ SDK: %s line %d\n", text, __LINE__); return 1; } } while (0)

/// @brief Exercise official Fast Sync and Bulk SDK requests and response decoders.
/// @return Zero when all assertions pass, otherwise one.
int main()
{
    static const uint8_t ids[] = {3U, 7U, 4U};
    static const uint8_t bytes[] = {0xFFU, 0xFFU, 0xFDU, 0U};
    FixturePort port;
    auto *packet = dynamixel::Protocol2PacketHandler::getInstance();

    for (uint32_t chunk : {1U, 2U, 7U, 256U})
    {
        SDK_CHECK(sdk_bus_init(chunk) == 0, "initialize component bus");
        dynamixel::GroupSyncWrite write(&port, packet, 132, 4);
        uint8_t stuffed[] = {0xFFU, 0xFFU, 0xFDU, 0U};
        for (uint8_t id : ids)
        {
            SDK_CHECK(write.addParam(id, stuffed), "C++ SDK Sync Write member");
        }
        SDK_CHECK(write.txPacket() == COMM_SUCCESS, "C++ SDK stuffed Sync Write");
        SDK_CHECK(sdk_bus_counter(3) == 3 && sdk_bus_counter(4) == 0,
                  "stuffed Sync Write updates all members without replies");
        for (uint8_t id : ids)
        {
            for (uint16_t offset = 0; offset < 4; ++offset)
            {
                SDK_CHECK(sdk_bus_get(id, static_cast<uint16_t>(132 + offset)) == stuffed[offset],
                          "C++ SDK transmitted stuffing round trips exactly");
            }
        }
        dynamixel::GroupBulkWrite bulk_write(&port, packet);
        SDK_CHECK(bulk_write.addParam(3, 140, 4, stuffed), "C++ Bulk Write first member");
        SDK_CHECK(bulk_write.addParam(7, 144, 2, stuffed), "C++ Bulk Write second member");
        SDK_CHECK(bulk_write.addParam(4, 148, 1, stuffed), "C++ Bulk Write third member");
        SDK_CHECK(bulk_write.txPacket() == COMM_SUCCESS && sdk_bus_counter(3) == 6,
                  "C++ SDK stuffed heterogeneous Bulk Write");
        for (uint8_t id : ids)
        {
            for (uint16_t offset = 0; offset < 128; ++offset)
            {
                SDK_CHECK(sdk_bus_set(id, static_cast<uint16_t>(132 + offset), bytes[offset % 4]) == 0,
                          "seed real component fixture table");
            }
        }
        dynamixel::GroupFastSyncRead sync(&port, packet, 132, 128);
        for (uint8_t id : ids)
        {
            SDK_CHECK(sync.addParam(id), "add Sync member in non-ID order");
        }
        SDK_CHECK(!sync.addParam(3), "official SDK rejects duplicate Sync member");
        SDK_CHECK(sync.txRxPacket() == COMM_SUCCESS, "Fast Sync txRxPacket");
        for (uint8_t id : ids)
        {
            uint8_t error = 255;
            SDK_CHECK(sync.isAvailable(id, 132, 128), "Fast Sync available");
            SDK_CHECK(sync.getData(id, 132, 4) == 0x00FDFFFFU, "unstuffed payload decoded by SDK");
            SDK_CHECK(!sync.getError(id, &error) && error == 0, "Fast Sync device error");
        }
        SDK_CHECK(sdk_bus_counter(2) == 0, "Fast Sync bridge has no callback faults");

        dynamixel::GroupFastBulkRead bulk(&port, packet);
        SDK_CHECK(bulk.addParam(3, 132, 4), "Bulk first member");
        SDK_CHECK(bulk.addParam(7, 136, 2), "Bulk second heterogeneous member");
        SDK_CHECK(bulk.addParam(4, 140, 1), "Bulk third heterogeneous member");
        SDK_CHECK(!bulk.addParam(7, 136, 2), "official SDK rejects duplicate Bulk member");
        SDK_CHECK(bulk.txRxPacket() == COMM_SUCCESS, "Fast Bulk txRxPacket");
        SDK_CHECK(bulk.getData(3, 132, 4) == 0x00FDFFFFU, "Bulk first decoded bytes");
        SDK_CHECK(bulk.getData(7, 136, 2) == 0xFFFFU, "Bulk second decoded bytes");
        SDK_CHECK(bulk.getData(4, 140, 1) == 0xFFU, "Bulk third decoded bytes");
        SDK_CHECK(sdk_bus_set(7, 512, 0x84) == 0, "set a protocol error plus alert");
        SDK_CHECK(bulk.txRxPacket() == COMM_SUCCESS, "Fast Bulk transport still succeeds with device error");
        uint8_t error = 0;
        SDK_CHECK(bulk.getError(7, &error) && error == 0x84, "actual SDK receives raw member error");
        SDK_CHECK(bulk.getData(7, 136, 2) == 0, "error member fixed-width data is zero padded");
        SDK_CHECK(bulk.getData(4, 140, 1) == 0xFFU, "next member remains correctly aligned");
        SDK_CHECK(sdk_bus_counter(2) == 0, "Fast Bulk bridge has no callback faults");

        SDK_CHECK(sdk_bus_set(7, 512, 0) == 0, "clear injected member error");
        std::vector<uint8_t> embedded;
        port.capture_only = true;
        for (uint8_t id : {3U, 4U})
        {
            uint8_t value = 0xAB;
            SDK_CHECK(packet->writeTxOnly(&port, id, 400, 1, &value) == COMM_SUCCESS,
                      "official SDK constructs nested Write packet");
            embedded.insert(embedded.end(), port.last_write.begin(), port.last_write.end());
        }
        port.capture_only = false;
        SDK_CHECK(embedded.size() <= 64, "nested request fixture capacity");
        for (size_t offset = 0; offset < 64; ++offset)
        {
            const uint8_t value = offset < embedded.size() ? embedded[offset] : 0;
            SDK_CHECK(sdk_bus_set(7, static_cast<uint16_t>(132 + offset), value) == 0,
                      "embed valid SDK requests in raw Fast response");
        }
        dynamixel::GroupFastSyncRead two_members(&port, packet, 132, 64);
        SDK_CHECK(two_members.addParam(3) && two_members.addParam(7), "two member chain");
        const uint32_t writes_before = sdk_bus_counter(3);
        SDK_CHECK(two_members.txRxPacket() == COMM_SUCCESS, "Fast payload contains complete instruction frames");
        SDK_CHECK(sdk_bus_get(3, 400) == 0 && sdk_bus_get(4, 400) == 0 &&
                  sdk_bus_counter(3) == writes_before,
                  "finished member and nonmember never execute nested raw payload");
        error = 255;
        SDK_CHECK(packet->write1ByteTxRx(&port, 4, 400, 0x5A, &error) == COMM_SUCCESS && error == 0,
                  "ordinary SDK Write recovers immediately after aggregate drain");
        SDK_CHECK(sdk_bus_get(4, 400) == 0x5A, "post-Fast write reaches spectator");
    }
    std::printf("PASS actual ROBOTIS C++ SDK: stuffed SyncWrite/BulkWrite, FastSyncRead/FastBulkRead, 4 chunk sizes, 404-byte aggregate, raw payload, errors, duplicates\n");
    return 0;
}
