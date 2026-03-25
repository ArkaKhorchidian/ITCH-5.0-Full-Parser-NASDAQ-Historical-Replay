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

#include <cstring>
#include <vector>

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
