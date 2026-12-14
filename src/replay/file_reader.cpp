// src/replay/file_reader.cpp
// Gzip-compressed .itch file reader implementation.
//
// Supports three read modes:
//   1. zlib gzFile API  (preferred — single dependency, streaming decompression)
//   2. popen("gunzip -c ...") fallback (if zlib not available)
//   3. Plain binary file (for pre-decompressed .itch files)
//
// Detection: file extension .gz → compressed; anything else → plain binary.
//
// The MoldUDP64 packet format requires reading complete packets, which
// may span read buffer boundaries. PacketReader handles this by maintaining
// an internal ring buffer and ensuring complete packets before dispatching.

#include "replay/file_reader.hpp"
#include "itch/moldudp64.hpp"
#include "itch/protocol.hpp"

#include <cstring>
#include <cassert>
#include <stdexcept>
#include <algorithm>

namespace itch {
namespace replay {

// ---------------------------------------------------------------------------
// FileReader
// ---------------------------------------------------------------------------

FileReader::FileReader(std::string path)
    : path_(std::move(path)) {
    is_gzip_ = is_gzip(path_);
}

FileReader::~FileReader() {
    close();
}

bool FileReader::is_gzip(std::string_view path) noexcept {
    if (path.size() < 3) return false;
    return path.substr(path.size() - 3) == ".gz";
}

bool FileReader::open() {
    if (is_open_) return true;

    if (is_gzip_) {
#if ITCH_HAS_ZLIB
        gz_file_ = gzopen(path_.c_str(), "rb");
        if (!gz_file_) return false;
        // Use a large internal zlib buffer for throughput
        gzbuffer(gz_file_, 256 * 1024);
        is_open_ = true;
        return true;
#else
        // Fallback: pipe through system gunzip.
        // Validate path contains no shell metacharacters before interpolation.
        for (char c : path_) {
            if (c == '\'' || c == '"' || c == '`' || c == '$' ||
                c == '\\' || c == ';' || c == '&' || c == '|' ||
                c == '<'  || c == '>' || c == '\n' || c == '\r') {
                throw std::invalid_argument(
                    "File path contains shell metacharacters: " + path_);
            }
        }
        std::string cmd = "gunzip -c '" + path_ + "'";
        pipe_file_ = popen(cmd.c_str(), "r");
        if (!pipe_file_) return false;
        is_open_ = true;
        return true;
#endif
    } else {
        plain_file_ = fopen(path_.c_str(), "rb");
        if (!plain_file_) return false;
        // Set a large I/O buffer
        setvbuf(plain_file_, nullptr, _IOFBF, 256 * 1024);
        is_open_ = true;
        return true;
    }
}

void FileReader::close() {
    if (!is_open_) return;

#if ITCH_HAS_ZLIB
    if (gz_file_) {
        gzclose(gz_file_);
        gz_file_ = nullptr;
    }
#endif
    if (plain_file_) {
        fclose(plain_file_);
        plain_file_ = nullptr;
    }
    if (pipe_file_) {
        pclose(pipe_file_);
        pipe_file_ = nullptr;
    }
    is_open_ = false;
}

ssize_t FileReader::read(uint8_t* buf, size_t count) {
    if (!is_open_ || !buf || count == 0) return 0;

    ssize_t n = 0;

#if ITCH_HAS_ZLIB
    if (gz_file_) {
        int r = gzread(gz_file_, buf, static_cast<unsigned>(count));
        if (r < 0) return -1;
        n = r;
    } else
#endif
    if (plain_file_) {
        n = static_cast<ssize_t>(fread(buf, 1, count, plain_file_));
        if (n == 0 && ferror(plain_file_)) return -1;
    } else if (pipe_file_) {
        n = static_cast<ssize_t>(fread(buf, 1, count, pipe_file_));
        if (n == 0 && ferror(pipe_file_)) return -1;
    }

    bytes_read_ += static_cast<uint64_t>(n);
    return n;
}

// ---------------------------------------------------------------------------
// PacketReader
// ---------------------------------------------------------------------------

PacketReader::PacketReader(FileReader& reader, size_t buffer_size)
    : reader_(reader)
    , buf_(buffer_size + moldudp64::HEADER_SIZE + 65536) {
}

bool PacketReader::ensure(size_t n) {
    // Compact the buffer if we're more than halfway through it
    if (buf_start_ > buf_.size() / 2 && buf_start_ > 0) {
        size_t avail = available();
        std::memmove(buf_.data(), buf_.data() + buf_start_, avail);
        buf_start_ = 0;
        buf_end_   = avail;
    }

    while (available() < n) {
        size_t capacity = buf_.size() - buf_end_;
        if (capacity == 0) {
            // Buffer full — this shouldn't happen if buffer is large enough
            return false;
        }
        ssize_t r = reader_.read(buf_.data() + buf_end_, capacity);
        if (r <= 0) return false;
        buf_end_ += static_cast<size_t>(r);
    }
    return true;
}

namespace {

// Spec length of each ITCH 5.0 message type (0 = unknown type).
size_t itch_message_length(uint8_t type) noexcept {
    switch (type) {
        case 'S': return sizeof(SystemEventMessage);
        case 'R': return sizeof(StockDirectoryMessage);
        case 'H': return sizeof(StockTradingActionMessage);
        case 'Y': return sizeof(RegSHORestrictionMessage);
        case 'L': return sizeof(MarketParticipantPositionMessage);
        case 'V': return sizeof(MWCBDeclineLevelMessage);
        case 'W': return sizeof(MWCBStatusMessage);
        case 'K': return sizeof(IPOQuotingPeriodUpdateMessage);
        case 'J': return sizeof(LULDAuctionCollarMessage);
        case 'h': return sizeof(OperationalHaltMessage);
        case 'A': return sizeof(AddOrderMessage);
        case 'F': return sizeof(AddOrderMPIDMessage);
        case 'E': return sizeof(OrderExecutedMessage);
        case 'C': return sizeof(OrderExecutedWithPriceMessage);
        case 'X': return sizeof(OrderCancelMessage);
        case 'D': return sizeof(OrderDeleteMessage);
        case 'U': return sizeof(OrderReplaceMessage);
        case 'P': return sizeof(TradeMessage);
        case 'Q': return sizeof(CrossTradeMessage);
        case 'B': return sizeof(BrokenTradeMessage);
        case 'I': return sizeof(NOIIMessage);
        case 'N': return sizeof(RPIIMessage);
        case 'O': return sizeof(DirectListingWithCapitalRaiseMessage);
        default:  return 0;
    }
}

} // namespace

PacketReader::Format PacketReader::detect_format() {
    ensure(3);  // may hit EOF on tiny files; decide on whatever is buffered
    if (available() < 3) return Format::MoldUDP64;
    const uint8_t* p = buf_.data() + buf_start_;
    const size_t len = (static_cast<size_t>(p[0]) << 8) | p[1];
    const size_t expected = itch_message_length(p[2]);
    return (expected != 0 && len == expected) ? Format::BinaryFile
                                              : Format::MoldUDP64;
}

uint64_t PacketReader::read_messages(
        std::function<void(const uint8_t*, uint16_t)> callback) {
    uint64_t count = 0;
    while (ensure(moldudp64::MSG_LEN_PREFIX)) {
        const uint8_t* p = buf_.data() + buf_start_;
        const uint16_t len = static_cast<uint16_t>((p[0] << 8) | p[1]);
        if (!ensure(moldudp64::MSG_LEN_PREFIX + len)) break;  // truncated tail
        p = buf_.data() + buf_start_;                          // ensure() may compact
        callback(p + moldudp64::MSG_LEN_PREFIX, len);
        consume(moldudp64::MSG_LEN_PREFIX + len);
        ++count;
    }
    return count;
}

uint64_t PacketReader::read_all(std::function<void(const uint8_t*, size_t)> callback) {
    using namespace moldudp64;

    while (true) {
        // Read the 20-byte MoldUDP64 packet header
        if (!ensure(HEADER_SIZE)) break;

        const uint8_t* hdr_ptr = buf_.data() + buf_start_;

        // Parse header to get message count
        ParsedHeader hdr;
        if (!parse_header(hdr_ptr, available(), hdr)) break;

        // Heartbeat packet: 0 messages, just the header
        if (hdr.message_count == 0) {
            consume(HEADER_SIZE);
            ++packets_read_;
            continue;
        }

        // Compute total packet size: header + sum of (2-byte length + message) for each msg.
        // We need to read ahead to know the total size. First read all message lengths.
        // To avoid double-parsing, we prefetch enough bytes for the header + worst-case messages.
        // ITCH messages are at most 50 bytes; with 2-byte prefix, 52 bytes each.
        size_t max_packet_size = HEADER_SIZE +
                                  static_cast<size_t>(hdr.message_count) * (2 + 50);

        // Ensure enough data is buffered
        if (!ensure(max_packet_size) && available() < HEADER_SIZE + 2) break;

        // Walk the message block to find the actual end of the packet
        size_t offset = HEADER_SIZE;
        size_t packet_end = HEADER_SIZE;
        bool truncated = false;

        for (uint16_t i = 0; i < hdr.message_count; ++i) {
            if (buf_start_ + offset + 2 > buf_end_) {
                truncated = true;
                break;
            }
            uint16_t msg_len_raw;
            std::memcpy(&msg_len_raw, buf_.data() + buf_start_ + offset, 2);
            uint16_t msg_len = __builtin_bswap16(msg_len_raw);
            // Bounds check: ensure the message body fits within the buffer
            if (buf_start_ + offset + 2 + msg_len > buf_end_) {
                truncated = true;
                break;
            }
            offset += 2 + static_cast<size_t>(msg_len);
        }

        if (truncated) {
            // Try to read more data
            if (!ensure(offset)) break;
        }

        packet_end = offset;

        if (buf_start_ + packet_end > buf_end_) break;

        // Deliver the complete packet (header + all messages)
        callback(buf_.data() + buf_start_, packet_end);
        consume(packet_end);
        ++packets_read_;
    }

    return packets_read_;
}

} // namespace replay
} // namespace itch
