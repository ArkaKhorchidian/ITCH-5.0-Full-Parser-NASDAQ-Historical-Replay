// include/itch/moldudp64.hpp
// MoldUDP64 transport framing for ITCH 5.0.
//
// MoldUDP64 is the transport protocol used to carry ITCH messages over UDP
// multicast. For historical replay from .itch files, the same framing is
// written sequentially to disk — the file is a sequence of MoldUDP64 packets.
//
// Packet structure (Section 2 of MoldUDP64 spec):
//
//   ┌─────────────────────────────┐
//   │  Session (10 bytes, ASCII)  │
//   │  SequenceNumber (8 bytes BE)│
//   │  MessageCount   (2 bytes BE)│  ← Total header: 20 bytes
//   ├─────────────────────────────┤
//   │  MessageLength  (2 bytes BE)│  ← Repeated MessageCount times
//   │  MessageData  (Length bytes)│
//   └─────────────────────────────┘
//
// Reference: https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/moldudp64.pdf

#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <arpa/inet.h>

namespace itch {
namespace moldudp64 {

// ---------------------------------------------------------------------------
// Constants
// ---------------------------------------------------------------------------
inline constexpr size_t SESSION_LEN     = 10;   // ASCII session identifier
inline constexpr size_t HEADER_SIZE     = 20;   // 10 + 8 + 2
inline constexpr size_t MSG_LEN_PREFIX  = 2;    // Per-message length prefix

// Special sequence numbers (Section 2.4)
inline constexpr uint64_t HEARTBEAT_SEQ = 0;    // MessageCount == 0 ⟹ heartbeat

// ---------------------------------------------------------------------------
// MoldUDP64 packet header (20 bytes, all multi-byte fields big-endian)
// ---------------------------------------------------------------------------
struct PacketHeader {
    char     session[SESSION_LEN];  // Space-padded ASCII session ID
    uint64_t sequence_number;       // First message sequence number (big-endian)
    uint16_t message_count;         // Number of messages in this packet (big-endian)
} __attribute__((packed));

static_assert(sizeof(PacketHeader) == 20, "MoldUDP64 PacketHeader must be 20 bytes");

// ---------------------------------------------------------------------------
// Parsed (host-endian) representation of a MoldUDP64 header.
// Call parse_header() to fill this from raw bytes.
// ---------------------------------------------------------------------------
struct ParsedHeader {
    char     session[SESSION_LEN + 1];  // Null-terminated session string
    uint64_t sequence_number;            // Host byte order
    uint16_t message_count;              // Host byte order
};

// ---------------------------------------------------------------------------
// Parse a MoldUDP64 packet header from raw bytes.
// The caller must ensure buf has at least HEADER_SIZE bytes available.
// Returns false if buf is nullptr.
// ---------------------------------------------------------------------------
inline bool parse_header(const uint8_t* buf, size_t buf_len, ParsedHeader& out) noexcept {
    if (!buf || buf_len < HEADER_SIZE) return false;

    const auto* hdr = reinterpret_cast<const PacketHeader*>(buf);

    // Copy session string and null-terminate
    std::memcpy(out.session, hdr->session, SESSION_LEN);
    out.session[SESSION_LEN] = '\0';

    // Sequence number: 8-byte big-endian uint64
    uint64_t seq_raw;
    std::memcpy(&seq_raw, &hdr->sequence_number, sizeof(seq_raw));
    out.sequence_number = __builtin_bswap64(seq_raw);

    // Message count: 2-byte big-endian uint16
    uint16_t count_raw;
    std::memcpy(&count_raw, &hdr->message_count, sizeof(count_raw));
    out.message_count = __builtin_bswap16(count_raw);

    return true;
}

// ---------------------------------------------------------------------------
// Iterator over messages within a single MoldUDP64 packet.
//
// Usage:
//   ParsedHeader hdr;
//   parse_header(buf, len, hdr);
//   MessageIterator it(buf + HEADER_SIZE, buf + len, hdr.message_count);
//   while (it.has_next()) {
//       auto [data, msg_len] = it.next();
//       process(data, msg_len);
//   }
// ---------------------------------------------------------------------------
class MessageIterator {
public:
    MessageIterator(const uint8_t* begin, const uint8_t* end, uint16_t count) noexcept
        : ptr_(begin), end_(end), remaining_(count) {}

    bool has_next() const noexcept {
        return remaining_ > 0 && ptr_ + MSG_LEN_PREFIX <= end_;
    }

    // Returns pointer to message data and message length.
    // Returns {nullptr, 0} if at end or truncated.
    std::pair<const uint8_t*, uint16_t> next() noexcept {
        if (!has_next()) return {nullptr, 0};

        // Read the 2-byte big-endian message length prefix
        uint16_t msg_len_raw;
        std::memcpy(&msg_len_raw, ptr_, sizeof(msg_len_raw));
        uint16_t msg_len = __builtin_bswap16(msg_len_raw);

        ptr_ += MSG_LEN_PREFIX;

        if (ptr_ + msg_len > end_) {
            // Truncated packet — do not advance
            ptr_ -= MSG_LEN_PREFIX;
            return {nullptr, 0};
        }

        const uint8_t* msg_data = ptr_;
        ptr_ += msg_len;
        --remaining_;

        return {msg_data, msg_len};
    }

    uint16_t remaining() const noexcept { return remaining_; }

private:
    const uint8_t* ptr_;
    const uint8_t* end_;
    uint16_t       remaining_;
};

// ---------------------------------------------------------------------------
// Gap detection: check if an incoming packet has a gap relative to the
// expected next sequence number (Section 2.5 of MoldUDP64 spec).
// Returns the number of missing messages, or 0 if no gap.
// ---------------------------------------------------------------------------
inline uint64_t detect_gap(uint64_t expected_seq, const ParsedHeader& hdr) noexcept {
    if (hdr.sequence_number > expected_seq) {
        return hdr.sequence_number - expected_seq;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Compute next expected sequence number after processing a packet.
// ---------------------------------------------------------------------------
inline uint64_t next_sequence(const ParsedHeader& hdr) noexcept {
    return hdr.sequence_number + hdr.message_count;
}

} // namespace moldudp64
} // namespace itch
