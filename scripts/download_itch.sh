#!/usr/bin/env bash
# scripts/download_itch.sh
# Download and decompress NASDAQ TotalView-ITCH 5.0 historical data.
#
# NASDAQ provides free historical ITCH data at:
#   https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/
#
# Files are named: YYYYMMDD.NASDAQ_ITCH50.gz
# Typical size: 5-12 GB compressed per trading day (~30-80 GB uncompressed)
#
# Usage:
#   ./scripts/download_itch.sh [date]
#   ./scripts/download_itch.sh 20231103
#
# Recommended: start with a low-volume day (Friday before a holiday)
# to minimize download time during development.

set -euo pipefail

DATA_DIR="$(dirname "$0")/../data"
mkdir -p "$DATA_DIR"

# Default to a specific date if not provided
DATE="${1:-20231103}"

# Validate date format
if ! [[ "$DATE" =~ ^[0-9]{8}$ ]]; then
    echo "Error: Date must be YYYYMMDD format (e.g. 20231103)"
    exit 1
fi

FILENAME="${DATE}.NASDAQ_ITCH50"
GZ_FILE="${DATA_DIR}/${FILENAME}.gz"
ITCH_FILE="${DATA_DIR}/${FILENAME}"

# Base URL for NASDAQ ITCH historical data
BASE_URL="https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH"

echo "=== NASDAQ TotalView-ITCH 5.0 Historical Data Downloader ==="
echo "Date:   $DATE"
echo "Target: $GZ_FILE"
echo ""

# Check if already downloaded
if [[ -f "$ITCH_FILE" ]]; then
    echo "Already exists (uncompressed): $ITCH_FILE"
    ls -lh "$ITCH_FILE"
    exit 0
fi

if [[ -f "$GZ_FILE" ]]; then
    echo "Compressed file exists: $GZ_FILE"
    echo "Decompressing..."
else
    echo "Downloading from NASDAQ..."
    echo "Note: Files are 5-12 GB compressed. This may take a while."
    echo ""

    # Try wget first, then curl
    if command -v wget &>/dev/null; then
        wget -c -P "$DATA_DIR" "${BASE_URL}/${FILENAME}.gz" || {
            echo ""
            echo "Download failed. Please download manually from:"
            echo "  ${BASE_URL}/${FILENAME}.gz"
            echo ""
            echo "Or browse available dates at:"
            echo "  https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/"
            exit 1
        }
    elif command -v curl &>/dev/null; then
        curl -C - -L -o "$GZ_FILE" "${BASE_URL}/${FILENAME}.gz" || {
            echo ""
            echo "Download failed. Please download manually from:"
            echo "  ${BASE_URL}/${FILENAME}.gz"
            exit 1
        }
    else
        echo "Error: neither wget nor curl found. Please install one and retry."
        echo "Or download manually: ${BASE_URL}/${FILENAME}.gz"
        exit 1
    fi
fi

# Decompress
if [[ -f "$GZ_FILE" ]]; then
    echo "Decompressing $GZ_FILE ..."
    echo "Warning: Uncompressed file may be 30-80 GB. Ensure sufficient disk space."

    if command -v gunzip &>/dev/null; then
        gunzip -k "$GZ_FILE"
    elif command -v pigz &>/dev/null; then
        # pigz is parallel gzip — much faster for large files
        pigz -dk "$GZ_FILE"
    else
        python3 -c "
import gzip, shutil, sys
with gzip.open('$GZ_FILE', 'rb') as f_in:
    with open('$ITCH_FILE', 'wb') as f_out:
        shutil.copyfileobj(f_in, f_out)
"
    fi

    echo ""
    echo "Done! ITCH file ready:"
    ls -lh "$ITCH_FILE"
    echo ""
    echo "Next steps:"
    echo "  1. Run: ./build/replay $ITCH_FILE --symbol AAPL --spread data/spread_AAPL.csv --verbose"
    echo "  2. Plot: python3 scripts/plot_spread.py data/spread_AAPL.csv"
fi
