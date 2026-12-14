# ITCH 5.0 Parser & NASDAQ Historical Replay

> **Want this from Python?** [`fastitch`](https://github.com/ArkaKhorchidian/fastitch) is the pip-installable companion: `pip install fastitch`, then one line gets you any message type as a Polars/pandas DataFrame, plus order-book snapshots.

**This repository uses real, publicly available NASDAQ historical data.** The order book reconstruction, spread analytics, and microstructure measures are computed from actual NASDAQ exchange feed data, not simulations. A spread curve generated from 300 million production ITCH messages is fundamentally different from anything produced by a synthetic order book model.

---

## Overview

A complete C++20 implementation of the NASDAQ TotalView-ITCH 5.0 binary protocol parser, with a historical data replay engine that:

1. Ingests real NASDAQ exchange data (free download, 5-12 GB per trading day)
2. Reconstructs the full limit order book tick-by-tick for any symbol
3. Produces research-grade market microstructure analytics:
   - Bid-ask spread distribution and intraday spread curve
   - Queue depth heatmap at each price level over time
   - Price impact by trade size (sqrt market impact relationship)
   - Kyle's lambda, Amihud illiquidity ratio, Trade-to-Order ratio

ITCH 5.0 is the native feed format for NASDAQ equities. Every HFT firm, exchange, and market data vendor that processes NASDAQ data consumes this format. Parsing it correctly — handling MoldUDP64 framing, 6-byte timestamps, fixed-point prices, and all 15 message types — is the entry-level protocol engineering competency for market data infrastructure roles.

---

## Data

NASDAQ provides free historical TotalView-ITCH 5.0 data at:

> **https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/**

No login required. One trading day = 200-400 million messages, 5-12 GB compressed.

```bash
# Download a trading day (5-12 GB download)
./scripts/download_itch.sh 20231103

# Or download manually and decompress:
gunzip 20231103.NASDAQ_ITCH50.gz
```

See [`data/README.md`](data/README.md) for full instructions.

---

## What This Produces

All outputs below are generated from real NASDAQ ITCH data in a single replay pass:

### Intraday Spread Curve
```bash
./build/replay 20231103.NASDAQ_ITCH50 --symbol AAPL --spread spread_AAPL.csv
python3 scripts/plot_spread.py spread_AAPL.csv --symbol AAPL
```
The U-shaped spread pattern (wide at open/close, narrow midday) emerges naturally from real data. This is the Kyle (1985) adverse selection story made visible.

### Queue Depth Heatmap
```bash
./build/replay 20231103.NASDAQ_ITCH50 --symbol AAPL --depth depth_AAPL.csv
python3 scripts/plot_depth.py depth_AAPL.csv --symbol AAPL
```
Shows how liquidity migrates toward the mid-price throughout the day and thins out near the close.

### Price Impact vs Trade Size
```bash
./build/replay 20231103.NASDAQ_ITCH50 --symbol AAPL --trades trades_AAPL.csv
python3 scripts/plot_trade_impact.py trades_AAPL.csv --symbol AAPL
```
The sqrt (concave) impact relationship emerges from the data — consistent with Almgren-Chriss and the empirical literature.

### Order Flow Seasonality
```bash
./build/replay 20231103.NASDAQ_ITCH50 --symbol AAPL --flow flow_AAPL.csv
python3 scripts/plot_order_flow.py flow_AAPL.csv --symbol AAPL
```
High activity at open/close, low midday. Cancel-to-trade ratios > 20:1 on HFT-heavy names.

---

## Architecture

```
ITCH .gz file
    │
    ▼
FileReader (zlib decompression, buffered I/O)
    │
    ▼
PacketReader (auto-detects NASDAQ BinaryFILE or MoldUDP64 framing)
    │ Detects sequence gaps (MoldUDP64 input)
    ▼
Parser (byte-order conversion, field extraction, handler dispatch)
    │
    ├──► BookBuilder (LOB per symbol: order_map + price-level maps)
    │        │ Validates best_bid < best_ask after every operation
    │        └──► Trades recorded with pre-trade mid-price
    │
    ├──► SpreadTracker  → spread_AAPL.csv
    ├──► DepthTracker   → depth_AAPL.csv
    ├──► TradeStats     → trades_AAPL.csv
    ├──► OrderFlow      → flow_AAPL.csv
    └──► MicroCalc      → micro_AAPL.csv
```

---

## Protocol Notes

### MoldUDP64 Transport Framing
ITCH messages are carried over UDP in MoldUDP64 packets. The historical files NASDAQ publishes use the simpler BinaryFILE layout instead: each message is preceded only by its 2-byte big-endian length, with no packet headers. The replay engine detects which layout a file uses; captured MoldUDP64 packets written back-to-back look like this:

```
┌─────────────────────────────┐
│  Session        (10 bytes)  │  ASCII, space-padded
│  SequenceNumber  (8 bytes)  │  uint64, big-endian
│  MessageCount    (2 bytes)  │  uint16, big-endian  ← Total header: 20 bytes
├─────────────────────────────┤
│  MessageLength   (2 bytes)  │  ┐ Repeated MessageCount
│  MessageData   (N bytes)    │  ┘ times
└─────────────────────────────┘
```

### 6-Byte Timestamps

ITCH timestamps are 6-byte big-endian nanoseconds since midnight. This is a non-standard integer width — the most common parser bug is reading 8 bytes instead of 6, corrupting adjacent fields.

```cpp
// Correct implementation (byte-by-byte):
inline uint64_t parse_timestamp(const uint8_t ts[6]) noexcept {
    return (uint64_t)ts[0] << 40 | (uint64_t)ts[1] << 32 |
           (uint64_t)ts[2] << 24 | (uint64_t)ts[3] << 16 |
           (uint64_t)ts[4] <<  8 | (uint64_t)ts[5];
}
```

### Fixed-Point Prices

Prices are uint32 with 4 implied decimal places. Raw value `1500000` = `$150.0000`.

```cpp
// NEVER convert to float for internal comparisons.
// Float conversion happens only at output/display time.
constexpr double to_display(uint32_t raw) { return raw / 10000.0; }
```

### Byte Order

Every multi-byte field is big-endian (network byte order):
- `uint16_t`: `__builtin_bswap16`
- `uint32_t`: `__builtin_bswap32`
- `uint64_t`: `__builtin_bswap64` (via `parse_uint64_be()`)
- 6-byte timestamps: `parse_timestamp()` (manual, byte-by-byte)

---

## Microstructure Analytics

All three measures are computed from first principles on raw ITCH data — no external econometrics library.

### Kyle's Lambda (1985)

```
ΔP_t = λ · Q_t + ε_t
```

Where `Q_t` = signed trade volume (positive = buy-initiated, negative = sell-initiated).
`λ` = price impact per unit order flow, estimated via OLS.
Higher `λ` = more informed trading / less liquid market.

### Amihud Illiquidity Ratio (2002)

```
ILLIQ = (1/T) Σ |r_t| / Volume_t
```

Ratio of price return to trade volume. Higher = more price impact per dollar traded.

### Trade-to-Order Ratio (TOI)

```
TOI = executed_volume / total_order_volume
```

Typical values:
- `TOI < 5%`: HFT-heavy stock (most orders cancelled before execution)
- `TOI > 20%`: Quieter stock (more orders get filled)

These measures connect raw ITCH bytes to the academic microstructure literature. Computing them from a live order book reconstruction, on real exchange data, is what makes this research-grade.

---

## Performance

Throughput target: **> 5 million ITCH messages/second** on a modern laptop.

The hot path avoids allocation:
- Parser dispatches to `std::function` callbacks (inlined in Release)
- BookBuilder operates on `std::map` and `std::deque` (STL containers, cache-friendly for typical book depth)
- `order_map_` is `std::unordered_map` for O(1) reference lookups

A full NASDAQ trading day (200-400M messages) completes in under 2 minutes on a modern NVMe system.

---

## Building & Running

### Prerequisites

```bash
# macOS
brew install cmake ninja zlib

# Ubuntu/Debian
sudo apt-get install cmake ninja-build zlib1g-dev g++-12
```

### Build

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

### Run Tests

```bash
cd build && ctest --output-on-failure
# Or individually:
./build/test_parser
./build/test_book_builder
./build/test_moldudp64
```

### Sanitizer Build

```bash
cmake -B build-san \
  -DCMAKE_CXX_FLAGS="-O1 -g -fsanitize=address,undefined" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build build-san -j$(nproc)
cd build-san && ctest
```

### Replay a Real ITCH File

```bash
# Full analytics for AAPL
./build/replay 20231103.NASDAQ_ITCH50.gz \
    --symbol AAPL \
    --spread data/spread_AAPL.csv \
    --depth  data/depth_AAPL.csv \
    --trades data/trades_AAPL.csv \
    --flow   data/flow_AAPL.csv \
    --micro  data/micro_AAPL.csv \
    --verbose

# Decode first 1000 messages
./build/decode 20231103.NASDAQ_ITCH50.gz --max-msgs 1000

# Print book state at 10:30 AM
./build/book_snapshot 20231103.NASDAQ_ITCH50.gz --symbol AAPL --time 10:30:00

# Microstructure statistics
./build/stats 20231103.NASDAQ_ITCH50.gz --symbol AAPL
```

### Visualize Results

```bash
python3 scripts/plot_spread.py       data/spread_AAPL.csv  --symbol AAPL
python3 scripts/plot_depth.py        data/depth_AAPL.csv   --symbol AAPL
python3 scripts/plot_trade_impact.py data/trades_AAPL.csv  --symbol AAPL
python3 scripts/plot_order_flow.py   data/flow_AAPL.csv    --symbol AAPL
```

---

## Repository Structure

```
itch-replay/
├── include/itch/          — Protocol structs, parser, MoldUDP64 framing
├── include/replay/        — File reader, replay engine, message store
├── include/book/          — Book builder, snapshots, multi-symbol book
├── include/analytics/     — Spread, depth, trades, order flow, microstructure
├── include/util/          — Timestamps, symbol directory
├── src/                   — Implementations (mirrors include/ structure)
├── tools/                 — CLI: replay, decode, book_snapshot, stats
├── test/                  — Google Test unit tests + synthetic fixture
├── scripts/               — Download script + Python visualization
├── data/                  — Data download instructions (ITCH files not committed)
└── CMakeLists.txt
```

---

## References

1. **NASDAQ TotalView-ITCH 5.0 Specification**
   https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHspecification.pdf

2. **MoldUDP64 Specification**
   https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/moldudp64.pdf

3. **NASDAQ Historical Data Portal** (free)
   https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/

4. **LOBSTER** (academic reconstructed ITCH data, for validation)
   https://lobsterdata.com/

5. Kyle, A.S. (1985). "Continuous auctions and insider trading."
   *Econometrica*, 53(6), 1315–1335. ← Kyle's lambda

6. Amihud, Y. (2002). "Illiquidity and stock returns."
   *Journal of Financial Markets*, 5(1), 31–56. ← Amihud illiquidity ratio

7. Almgren, R. et al. (2005). "Direct estimation of equity market impact."
   *Risk*, 18(7), 58–62. ← sqrt market impact

8. Gould, M.D. et al. (2013). "Limit order books."
   *Quantitative Finance*, 13(11), 1709–1742. ← LOB survey

---

## Portfolio Context

This is the ninth repository in a quant infrastructure portfolio, and the one that ties everything together:

| Repo | Purpose | Integration Here |
|------|---------|-----------------|
| lob-simulator | Order book data structures | Book builder architecture |
| market-impact-model | Almgren-Chriss | Compare vs empirical impact |
| latency-harness | RDTSC timing | Benchmark replay throughput |
| factor-model-alpha | Factor research | ITCH-derived alpha signals |
| regime-vol-forecasting | Vol modeling | Realized vol from ITCH trades |
| lockfree-spsc | Feed queue | ITCH ingestion pipeline |
| fix-parser | Protocol engineering | FIX ↔ ITCH comparison |
| multicast-analyzer | UDP/multicast | MoldUDP64 gap detection |
| **itch-replay** | **This repo** | **Real data, full circle** |
