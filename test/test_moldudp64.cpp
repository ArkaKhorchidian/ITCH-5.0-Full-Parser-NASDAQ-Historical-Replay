// test/test_moldudp64.cpp
// MoldUDP64 framing and sequence number handling tests.
//
// Tests:
//   1. Header parsing: session, sequence number, message count
//   2. Message iteration within a packet
//   3. Heartbeat packet (message_count == 0)
//   4. Gap detection
//   5. Next sequence number computation
//   6. Truncated packet handling

#include <gtest/gtest.h>
#include "itch/moldudp64.hpp"
#include "replay/replay_engine.hpp"

#include <cstring>
#include <vector>
#include <cstdio>
#include <string>
#include <unistd.h>

using namespace itch::moldudp64;

// ---------------------------------------------------------------------------
// Helper: build a raw MoldUDP64 packet in memory
// ---------------------------------------------------------------------------
static void write_be16(uint8_t* buf, uint16_t val) {
    buf[0] = (val >> 8) & 0xFF;
    buf[1] = (val >> 0) & 0xFF;
}

static void write_be64(uint8_t* buf, uint64_t val) {
    buf[0] = (val >> 56) & 0xFF;
    buf[1] = (val >> 48) & 0xFF;
    buf[2] = (val >> 40) & 0xFF;
    buf[3] = (val >> 32) & 0xFF;
    buf[4] = (val >> 24) & 0xFF;
    buf[5] = (val >> 16) & 0xFF;
    buf[6] = (val >>  8) & 0xFF;
    buf[7] = (val >>  0) & 0xFF;
}

// Build a complete MoldUDP64 packet.
// messages: vector of (message_data)
static std::vector<uint8_t> build_packet(
    const char* session_str,
    uint64_t    seq_num,
    const std::vector<std::vector<uint8_t>>& messages)
{
    // Header size + sum of (2 + msg.size()) for each msg
    size_t total = HEADER_SIZE;
    for (const auto& m : messages) total += 2 + m.size();

    std::vector<uint8_t> pkt(total, 0);

    // Session (10 bytes, space-padded)
    memset(pkt.data(), ' ', SESSION_LEN);
    size_t slen = strlen(session_str);
    memcpy(pkt.data(), session_str, std::min(slen, SESSION_LEN));

    // Sequence number (8 bytes big-endian)
    write_be64(pkt.data() + 10, seq_num);

    // Message count (2 bytes big-endian)
    write_be16(pkt.data() + 18, static_cast<uint16_t>(messages.size()));

    // Messages
    size_t offset = HEADER_SIZE;
    for (const auto& m : messages) {
        write_be16(pkt.data() + offset, static_cast<uint16_t>(m.size()));
        offset += 2;
        memcpy(pkt.data() + offset, m.data(), m.size());
        offset += m.size();
    }

    return pkt;
}

// ---------------------------------------------------------------------------
// Test: Header parsing
// ---------------------------------------------------------------------------
TEST(MoldUDP64Test, ParseHeader_Basic) {
    auto pkt = build_packet("TESTSES01 ", 42ULL, {});

    ParsedHeader hdr;
    bool ok = parse_header(pkt.data(), pkt.size(), hdr);

    EXPECT_TRUE(ok);
    EXPECT_EQ(std::string(hdr.session), "TESTSES01 ");
    EXPECT_EQ(hdr.sequence_number, 42ULL);
    EXPECT_EQ(hdr.message_count, 0);
}

TEST(MoldUDP64Test, ParseHeader_SequenceNumber) {
    auto pkt = build_packet("SESSION123", 123456789ULL, {});

    ParsedHeader hdr;
    parse_header(pkt.data(), pkt.size(), hdr);

    EXPECT_EQ(hdr.sequence_number, 123456789ULL);
}

TEST(MoldUDP64Test, ParseHeader_NullBuffer) {
    ParsedHeader hdr;
    bool ok = parse_header(nullptr, 0, hdr);
    EXPECT_FALSE(ok);
}

TEST(MoldUDP64Test, ParseHeader_TooShort) {
    uint8_t buf[10] = {};
    ParsedHeader hdr;
    bool ok = parse_header(buf, 10, hdr);
    EXPECT_FALSE(ok);
}

// ---------------------------------------------------------------------------
// Test: Heartbeat packet (0 messages)
// ---------------------------------------------------------------------------
TEST(MoldUDP64Test, HeartbeatPacket) {
    auto pkt = build_packet("SESSION   ", 100ULL, {});

    ParsedHeader hdr;
    parse_header(pkt.data(), pkt.size(), hdr);

    EXPECT_EQ(hdr.message_count, 0);
    EXPECT_EQ(pkt.size(), HEADER_SIZE);
}

// ---------------------------------------------------------------------------
// Test: Message iteration — single message
// ---------------------------------------------------------------------------
TEST(MoldUDP64Test, SingleMessage) {
    std::vector<uint8_t> msg = {'A', 0x00, 0x01, 0x00, 0x02};
    auto pkt = build_packet("SESSION   ", 1ULL, {msg});

    ParsedHeader hdr;
    parse_header(pkt.data(), pkt.size(), hdr);
    EXPECT_EQ(hdr.message_count, 1);

    MessageIterator it(pkt.data() + HEADER_SIZE, pkt.data() + pkt.size(), hdr.message_count);

    EXPECT_TRUE(it.has_next());
    auto [data, len] = it.next();
    ASSERT_NE(data, nullptr);
    EXPECT_EQ(len, static_cast<uint16_t>(msg.size()));
    EXPECT_EQ(data[0], 'A');
    EXPECT_FALSE(it.has_next());
}

// ---------------------------------------------------------------------------
// Test: Message iteration — multiple messages
// ---------------------------------------------------------------------------
TEST(MoldUDP64Test, MultipleMessages) {
    std::vector<std::vector<uint8_t>> msgs = {
        {'S', 0x01},        // SystemEvent
        {'R', 0x02, 0x03},  // StockDirectory
        {'A', 0x04},        // AddOrder
    };
    auto pkt = build_packet("SESSION   ", 10ULL, msgs);

    ParsedHeader hdr;
    parse_header(pkt.data(), pkt.size(), hdr);
    EXPECT_EQ(hdr.message_count, 3);

    MessageIterator it(pkt.data() + HEADER_SIZE, pkt.data() + pkt.size(), hdr.message_count);

    int count = 0;
    char expected_types[] = {'S', 'R', 'A'};
    while (it.has_next()) {
        auto [data, len] = it.next();
        ASSERT_NE(data, nullptr);
        EXPECT_EQ(data[0], expected_types[count]);
        ++count;
    }
    EXPECT_EQ(count, 3);
    EXPECT_EQ(it.remaining(), 0);
}

// ---------------------------------------------------------------------------
// Test: Gap detection — no gap
// ---------------------------------------------------------------------------
TEST(MoldUDP64Test, GapDetection_NoGap) {
    ParsedHeader hdr;
    hdr.sequence_number = 100;
    hdr.message_count   = 5;

    uint64_t gap = detect_gap(100, hdr);
    EXPECT_EQ(gap, 0ULL);
}

// ---------------------------------------------------------------------------
// Test: Gap detection — with gap
// ---------------------------------------------------------------------------
TEST(MoldUDP64Test, GapDetection_WithGap) {
    ParsedHeader hdr;
    hdr.sequence_number = 110;  // Expected 100, got 110 → gap of 10
    hdr.message_count   = 5;

    uint64_t gap = detect_gap(100, hdr);
    EXPECT_EQ(gap, 10ULL);
}

// ---------------------------------------------------------------------------
// Test: Next sequence number
// ---------------------------------------------------------------------------
TEST(MoldUDP64Test, NextSequence) {
    ParsedHeader hdr;
    hdr.sequence_number = 50;
    hdr.message_count   = 7;

    EXPECT_EQ(next_sequence(hdr), 57ULL);
}

TEST(MoldUDP64Test, NextSequence_Heartbeat) {
    ParsedHeader hdr;
    hdr.sequence_number = 50;
    hdr.message_count   = 0;  // Heartbeat doesn't advance sequence

    EXPECT_EQ(next_sequence(hdr), 50ULL);
}

// ---------------------------------------------------------------------------
// Test: Replay skips duplicate / retransmitted MoldUDP64 packets
//
// Captures merged from A/B feeds or retransmission requests contain packets
// whose sequence range was already processed. They must not be dispatched a
// second time, and they must not wind the expected sequence number back
// (which made the next new packet look like a gap).
// ---------------------------------------------------------------------------
namespace {
std::vector<uint8_t> dup_test_add(uint64_t ref) {
    std::vector<uint8_t> m(36, 0);
    m[0] = 'A';
    m[2] = 1;                                   // locate = 1
    for (int i = 0; i < 8; ++i) m[11 + i] = static_cast<uint8_t>(ref >> (8 * (7 - i)));
    m[19] = 'B';
    m[23] = 100;                                // shares = 100
    memcpy(m.data() + 24, "AAPL    ", 8);
    m[33] = 0x16; m[34] = 0xE3; m[35] = 0x60;   // price = 1500000
    return m;
}
}  // namespace

TEST(MoldUDP64Test, ReplaySkipsDuplicatePackets) {
    std::vector<uint8_t> file;
    auto add = [&](uint64_t seq, std::vector<std::vector<uint8_t>> msgs) {
        auto pkt = build_packet("SESSION001", seq, msgs);
        file.insert(file.end(), pkt.begin(), pkt.end());
    };
    add(1, {dup_test_add(1), dup_test_add(2)});   // seq 1-2
    add(3, {dup_test_add(3), dup_test_add(4)});   // seq 3-4
    add(1, {dup_test_add(1), dup_test_add(2)});   // retransmission of 1-2
    add(4, {dup_test_add(4), dup_test_add(5)});   // overlaps: 4 old, 5 new
    add(6, {dup_test_add(6)});                    // seq 6

    std::string path = "/tmp/itch_dup_" + std::to_string(getpid()) + ".itch";
    FILE* f = std::fopen(path.c_str(), "wb");
    std::fwrite(file.data(), 1, file.size(), f);
    std::fclose(f);

    itch::replay::ReplayEngine engine;
    std::vector<uint64_t> refs;
    engine.on_add_order([&](const itch::ParsedAddOrder& m) { refs.push_back(m.order_ref_number); });
    auto stats = engine.replay(path);
    std::remove(path.c_str());

    EXPECT_EQ(refs, (std::vector<uint64_t>{1, 2, 3, 4, 5, 6}));
    EXPECT_EQ(stats.total_messages, 6u);
    EXPECT_EQ(stats.gap_count, 0u);
}

// ---------------------------------------------------------------------------
// Test: MessageIterator — empty packet
// ---------------------------------------------------------------------------
TEST(MoldUDP64Test, EmptyIterator) {
    uint8_t buf[HEADER_SIZE] = {};
    MessageIterator it(buf + HEADER_SIZE, buf + HEADER_SIZE, 0);
    EXPECT_FALSE(it.has_next());
}

// ---------------------------------------------------------------------------
// Test: Large sequence number (uint64 boundary)
// ---------------------------------------------------------------------------
TEST(MoldUDP64Test, LargeSequenceNumber) {
    uint64_t large_seq = 0xFFFFFFFFFFFFFF00ULL;
    auto pkt = build_packet("SESS      ", large_seq, {});

    ParsedHeader hdr;
    parse_header(pkt.data(), pkt.size(), hdr);
    EXPECT_EQ(hdr.sequence_number, large_seq);
}

// ---------------------------------------------------------------------------
// Test: Session string is properly null-terminated
// ---------------------------------------------------------------------------
TEST(MoldUDP64Test, SessionNullTerminated) {
    auto pkt = build_packet("ABCDE12345", 1ULL, {});

    ParsedHeader hdr;
    parse_header(pkt.data(), pkt.size(), hdr);

    // Must be exactly null-terminated after 10 chars
    EXPECT_EQ(hdr.session[SESSION_LEN], '\0');
    EXPECT_EQ(std::string(hdr.session), "ABCDE12345");
}

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

// ---------------------------------------------------------------------------
// Replay of NASDAQ historical files (BinaryFILE format)
//
// The files published at emi.nasdaq.com (e.g. 01302019.NASDAQ_ITCH50.gz) are
// NOT MoldUDP64 captures: they are a plain sequence of
//   [2-byte big-endian length][ITCH message]
// records with no 20-byte packet headers. ReplayEngine must decode them.
// ---------------------------------------------------------------------------
#include "replay/replay_engine.hpp"
#include <cstdio>
#include <unistd.h>

namespace {

void append_be(std::vector<uint8_t>& v, uint64_t x, int n) {
    for (int i = n - 1; i >= 0; --i) v.push_back(static_cast<uint8_t>(x >> (8 * i)));
}

std::vector<uint8_t> msg_system_event(char code) {
    std::vector<uint8_t> m(12, 0);
    m[0] = 'S'; m[11] = static_cast<uint8_t>(code);
    return m;
}

std::vector<uint8_t> msg_add_order(uint64_t ref, char side, uint32_t shares, uint32_t px) {
    std::vector<uint8_t> m;
    m.push_back('A');
    append_be(m, 1, 2); append_be(m, 0, 2); append_be(m, 34200000000000ULL, 6);
    append_be(m, ref, 8);
    m.push_back(static_cast<uint8_t>(side));
    append_be(m, shares, 4);
    for (char c : std::string("AAPL    ")) m.push_back(static_cast<uint8_t>(c));
    append_be(m, px, 4);
    return m;
}

std::string write_temp(const std::vector<uint8_t>& bytes, const char* tag) {
    std::string path = std::string("/tmp/itch_") + tag + "_" + std::to_string(getpid()) + ".itch";
    FILE* f = std::fopen(path.c_str(), "wb");
    std::fwrite(bytes.data(), 1, bytes.size(), f);
    std::fclose(f);
    return path;
}

} // namespace

TEST(ReplayFormatTest, NasdaqBinaryFileIsDecoded) {
    std::vector<std::vector<uint8_t>> msgs = {
        msg_system_event('O'),
        msg_add_order(1, 'B', 100, 1500000),
        msg_add_order(2, 'S', 200, 1500100),
        msg_system_event('C'),
    };
    std::vector<uint8_t> file;
    for (const auto& m : msgs) {
        append_be(file, m.size(), 2);
        file.insert(file.end(), m.begin(), m.end());
    }
    std::string path = write_temp(file, "binaryfile");

    itch::replay::ReplayEngine engine;
    std::vector<uint64_t> refs;
    std::vector<char> events;
    engine.on_add_order([&](const itch::ParsedAddOrder& m) { refs.push_back(m.order_ref_number); });
    engine.on_system_event([&](const itch::ParsedSystemEvent& m) { events.push_back(m.event_code); });
    auto stats = engine.replay(path);
    std::remove(path.c_str());

    EXPECT_EQ(stats.total_messages, 4u);
    EXPECT_EQ(stats.parse_stats.add_orders, 2u);
    EXPECT_EQ(refs, (std::vector<uint64_t>{1, 2}));
    EXPECT_EQ(events, (std::vector<char>{'O', 'C'}));
    EXPECT_EQ(stats.gap_count, 0u);
}

// The MoldUDP64-framed layout (as written by gen_synthetic) must keep working.
TEST(ReplayFormatTest, MoldUdp64FileStillDecoded) {
    std::vector<uint8_t> file;
    auto add_pkt = [&](uint64_t seq, const std::vector<uint8_t>& m) {
        auto pkt = build_packet("SYNTHETIC ", seq, {m});
        file.insert(file.end(), pkt.begin(), pkt.end());
    };
    add_pkt(1, msg_system_event('O'));
    add_pkt(2, msg_add_order(7, 'B', 100, 1500000));
    std::string path = write_temp(file, "mold");

    itch::replay::ReplayEngine engine;
    uint64_t adds = 0;
    engine.on_add_order([&](const itch::ParsedAddOrder&) { ++adds; });
    auto stats = engine.replay(path);
    std::remove(path.c_str());

    EXPECT_EQ(stats.total_packets, 2u);
    EXPECT_EQ(stats.total_messages, 2u);
    EXPECT_EQ(adds, 1u);
}
