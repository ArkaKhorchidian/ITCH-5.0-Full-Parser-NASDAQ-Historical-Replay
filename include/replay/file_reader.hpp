// include/replay/file_reader.hpp
// Gzip-compressed .itch file reader.
//
// NASDAQ historical ITCH files are distributed as gzip-compressed binary
// files (e.g. 20231103.NASDAQ_ITCH50.gz). This reader handles both:
//   1. Compressed .gz files (using zlib or popen/gunzip fallback)
//   2. Uncompressed .itch files (plain binary)
//
// Two on-disk layouts are supported (see PacketReader::detect_format):
//   * NASDAQ BinaryFILE — the format of the historical files published at
//     emi.nasdaq.com: a plain sequence of [2-byte BE length][ITCH message].
//   * MoldUDP64 — captured packets written contiguously, each a 20-byte
//     MoldUDP64 header followed by length-prefixed ITCH messages.
//
// Usage:
//   FileReader reader("20231103.NASDAQ_ITCH50.gz");
//   if (!reader.open()) { /* handle error */ }
//   std::vector<uint8_t> buf(64 * 1024);
//   size_t n;
//   while ((n = reader.read(buf.data(), buf.size())) > 0) {
//       // process n bytes
//   }
//   reader.close();

#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <memory>
#include <functional>
#include <vector>

// zlib provides gzFile and gzip decompression.
// If not available, we fall back to popen("gunzip -c ...")
#if __has_include(<zlib.h>)
#   include <zlib.h>
#   define ITCH_HAS_ZLIB 1
#else
#   define ITCH_HAS_ZLIB 0
#endif

namespace itch {
namespace replay {

// ---------------------------------------------------------------------------
// FileReader: sequential read of a (possibly gzip-compressed) ITCH file.
// Presents a plain byte-stream interface regardless of compression.
// ---------------------------------------------------------------------------
class FileReader {
public:
    explicit FileReader(std::string path);
    ~FileReader();

    // Non-copyable, movable
    FileReader(const FileReader&)            = delete;
    FileReader& operator=(const FileReader&) = delete;
    FileReader(FileReader&&)                 = default;

    // Open the file. Returns true on success.
    bool open();

    // Close the file (safe to call multiple times).
    void close();

    bool is_open() const noexcept { return is_open_; }

    // Read up to count bytes into buf.
    // Returns number of bytes actually read (0 = EOF).
    // Returns -1 on error.
    ssize_t read(uint8_t* buf, size_t count);

    // Total bytes consumed so far
    uint64_t bytes_read() const noexcept { return bytes_read_; }

    // File path
    const std::string& path() const noexcept { return path_; }

    // Returns true if the file appears to be gzip-compressed based on extension
    static bool is_gzip(std::string_view path) noexcept;

private:
    std::string path_;
    bool        is_open_  = false;
    bool        is_gzip_  = false;
    uint64_t    bytes_read_ = 0;

#if ITCH_HAS_ZLIB
    gzFile gz_file_ = nullptr;
#endif
    FILE*  plain_file_ = nullptr;
    FILE*  pipe_file_  = nullptr;  // popen fallback
};

// ---------------------------------------------------------------------------
// PacketReader: reads complete MoldUDP64 packets from a FileReader.
//
// Handles partial reads and maintains an internal buffer. The user
// receives complete packet buffers ready for MoldUDP64 parsing.
//
// Callback receives: (packet_data, packet_byte_length)
// ---------------------------------------------------------------------------
class PacketReader {
public:
    explicit PacketReader(FileReader& reader, size_t buffer_size = 4 * 1024 * 1024);

    enum class Format { MoldUDP64, BinaryFile };

    // Peek at the start of the stream (without consuming it) to decide its
    // framing. A BinaryFILE starts with a length prefix that equals the
    // spec length of the message type that follows it (normally 00 0C 'S');
    // a MoldUDP64 stream starts with a 10-byte ASCII session id, whose first
    // two bytes are never a valid ITCH message length.
    Format detect_format();

    // BinaryFILE: call callback for every length-prefixed message.
    // Returns the number of messages delivered.
    uint64_t read_messages(std::function<void(const uint8_t*, uint16_t)> callback);

    // Read and process all packets, calling callback for each complete packet.
    // Returns total number of MoldUDP64 packets processed.
    uint64_t read_all(std::function<void(const uint8_t*, size_t)> callback);

    uint64_t packets_read()  const noexcept { return packets_read_; }
    uint64_t bytes_consumed() const noexcept { return bytes_consumed_; }

private:
    FileReader&          reader_;
    std::vector<uint8_t> buf_;
    size_t               buf_start_ = 0;
    size_t               buf_end_   = 0;
    uint64_t             packets_read_   = 0;
    uint64_t             bytes_consumed_ = 0;

    // Ensure at least n bytes are available in the buffer.
    // Returns false if EOF or error.
    bool ensure(size_t n);

    // Consume n bytes from the front of the buffer
    void consume(size_t n) noexcept {
        buf_start_ += n;
        bytes_consumed_ += n;
    }

    size_t available() const noexcept { return buf_end_ - buf_start_; }
};

} // namespace replay
} // namespace itch
