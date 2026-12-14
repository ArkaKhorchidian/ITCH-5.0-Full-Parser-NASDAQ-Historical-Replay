# NASDAQ TotalView-ITCH 5.0 Historical Data

## How to Get Real NASDAQ Data

NASDAQ provides **free** historical TotalView-ITCH 5.0 data at:

> https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/

No login or registration required. Files are available for every trading day.

### Automated Download

```bash
# Download and decompress a specific date
chmod +x scripts/download_itch.sh
./scripts/download_itch.sh 20231103

# The decompressed file will be at: data/20231103.NASDAQ_ITCH50
```

### Manual Download

1. Visit https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/
2. Choose a date (recommend a low-volume day for initial development)
3. Download the `.gz` file (5-12 GB compressed)
4. Decompress:
   ```bash
   gunzip -k 20231103.NASDAQ_ITCH50.gz
   # Or for faster decompression with pigz:
   pigz -dk 20231103.NASDAQ_ITCH50.gz
   ```

### File Information

| Property | Value |
|----------|-------|
| Format | ITCH 5.0 BinaryFILE (2-byte length + message, no MoldUDP64 headers) |
| Compressed size | 5-12 GB per day |
| Uncompressed size | 30-80 GB per day |
| Messages per day | 200-400 million |
| Symbols | ~8,000 (full NASDAQ universe) |

### Recommended Starting Points

- **Low volume day**: Friday before a holiday (smaller file)
- **High volume day**: Any Monday or day with major news (more executions)
- **Specific event**: Fed announcement days show interesting spread patterns

### File Naming

```
YYYYMMDD.NASDAQ_ITCH50.gz   — Compressed
YYYYMMDD.NASDAQ_ITCH50      — Uncompressed
```

Example: `20231103.NASDAQ_ITCH50.gz` = November 3, 2023

### After Download

Run the replay tool to produce analytics CSVs:

```bash
./build/replay data/20231103.NASDAQ_ITCH50 \
    --symbol AAPL \
    --spread data/spread_AAPL.csv \
    --depth  data/depth_AAPL.csv \
    --trades data/trades_AAPL.csv \
    --flow   data/flow_AAPL.csv \
    --micro  data/micro_AAPL.csv \
    --verbose
```

Then visualize:

```bash
python3 scripts/plot_spread.py     data/spread_AAPL.csv --symbol AAPL
python3 scripts/plot_depth.py      data/depth_AAPL.csv  --symbol AAPL
python3 scripts/plot_trade_impact.py data/trades_AAPL.csv --symbol AAPL
python3 scripts/plot_order_flow.py data/flow_AAPL.csv   --symbol AAPL
```

### Note on Data Size

A full trading day file is large. For development:
1. Start with a compressed `.gz` file (the reader handles decompression inline)
2. Or decompress once and work with the plain binary
3. Use `--symbol AAPL` to focus analysis on one stock

**The key point**: this repository works with actual NASDAQ exchange data, not
simulations. The analytics — spread curves, depth heatmaps, Kyle's lambda,
Amihud ILLIQ — are computed from real production feed data.
