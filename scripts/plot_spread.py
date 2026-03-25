#!/usr/bin/env python3
"""
scripts/plot_spread.py
Intraday bid-ask spread visualization from ITCH replay output.

Generates two plots:
  1. Intraday spread curve: time-weighted spread over the trading day
     Expected pattern: U-shaped (wide at open, narrow midday, wide at close)
  2. Spread distribution histogram with heavy-tail annotation

Usage:
    python3 scripts/plot_spread.py <spread_csv> [--symbol SYM] [--output fig.png]

Input CSV format (from replay --spread):
    timestamp_ns,bid,ask,spread_bps,mid_price_x2
"""

import argparse
import sys
import os

import numpy as np
import pandas as pd
import matplotlib
matplotlib.use('Agg')  # Non-interactive backend
import matplotlib.pyplot as plt
import matplotlib.dates as mdates
from datetime import datetime, timedelta


def ns_to_time(ns_series, trading_date=None):
    """Convert nanoseconds-since-midnight to datetime objects."""
    base = datetime(2000, 1, 1) if trading_date is None else trading_date
    return [base + timedelta(seconds=float(ns) / 1e9) for ns in ns_series]


def bucket_spread(df, bucket_seconds=60):
    """Aggregate spread into time buckets and compute mean/median."""
    df = df.copy()
    df['bucket_ns'] = (df['timestamp_ns'] // (bucket_seconds * int(1e9))) * (bucket_seconds * int(1e9))

    grouped = df.groupby('bucket_ns')['spread_bps'].agg(['mean', 'median', 'std', 'count'])
    grouped.index = [ns / 1e9 for ns in grouped.index]  # Convert to seconds
    return grouped


def main():
    parser = argparse.ArgumentParser(description='Plot ITCH spread analytics')
    parser.add_argument('spread_csv', help='Spread CSV from replay tool')
    parser.add_argument('--symbol', default='', help='Symbol name for title')
    parser.add_argument('--output', default='spread_analysis.png', help='Output PNG file')
    parser.add_argument('--bucket', type=int, default=60, help='Time bucket in seconds (default: 60)')
    parser.add_argument('--core-hours', action='store_true',
                        help='Filter to 9:30am-4:00pm only')
    args = parser.parse_args()

    if not os.path.exists(args.spread_csv):
        print(f"Error: {args.spread_csv} not found")
        sys.exit(1)

    print(f"Loading {args.spread_csv}...")
    df = pd.read_csv(args.spread_csv)
    print(f"  Loaded {len(df):,} spread observations")

    if df.empty:
        print("Error: empty CSV")
        sys.exit(1)

    # Filter to core trading hours if requested
    if args.core_hours:
        market_open_ns  = 9 * 3600 * int(1e9) + 30 * 60 * int(1e9)
        market_close_ns = 16 * 3600 * int(1e9)
        df = df[(df['timestamp_ns'] >= market_open_ns) &
                (df['timestamp_ns'] < market_close_ns)]
        print(f"  After core-hours filter: {len(df):,} observations")

    # Convert timestamps to time-of-day (hours since midnight)
    df['hour'] = df['timestamp_ns'] / (3600 * 1e9)

    # -----------------------------------------------------------------------
    # Figure: 2 subplots
    # -----------------------------------------------------------------------
    fig, axes = plt.subplots(1, 2, figsize=(14, 6))
    fig.suptitle(f'Bid-Ask Spread Analysis — {args.symbol or "All Symbols"}\n'
                 f'Source: NASDAQ TotalView-ITCH 5.0 (real exchange data)',
                 fontsize=13, fontweight='bold')

    # -----------------------------------------------------------------------
    # Plot 1: Intraday spread curve
    # -----------------------------------------------------------------------
    ax1 = axes[0]
    bucketed = bucket_spread(df, args.bucket)

    # x-axis: hours since midnight
    x = np.array(bucketed.index) / 3600.0
    y_mean   = bucketed['mean'].values
    y_median = bucketed['median'].values
    y_std    = bucketed['std'].fillna(0).values

    # Core trading hours
    mask = (x >= 9.5) & (x <= 16.0)
    x_core = x[mask]
    y_mean_core   = y_mean[mask]
    y_median_core = y_median[mask]
    y_std_core    = y_std[mask]

    ax1.plot(x_core, y_mean_core, color='steelblue', linewidth=1.5,
             label='Mean spread (bps)', zorder=3)
    ax1.plot(x_core, y_median_core, color='darkorange', linewidth=1.5,
             linestyle='--', label='Median spread (bps)', zorder=3)
    ax1.fill_between(x_core,
                     y_mean_core - y_std_core,
                     y_mean_core + y_std_core,
                     alpha=0.2, color='steelblue', label='±1 std dev')

    # Mark market open and close
    ax1.axvline(9.5,  color='green', linestyle=':', alpha=0.7, label='Market open (9:30)')
    ax1.axvline(16.0, color='red',   linestyle=':', alpha=0.7, label='Market close (4:00)')

    ax1.set_xlabel('Time of Day (hours)', fontsize=11)
    ax1.set_ylabel('Spread (basis points)', fontsize=11)
    ax1.set_title('Intraday Spread Curve\n(U-shape expected)', fontsize=11)
    ax1.legend(fontsize=9)
    ax1.set_xlim([9.0, 16.5])
    ax1.grid(True, alpha=0.3)

    # Annotate U-shape if visible
    if len(y_mean_core) > 10:
        ax1.text(0.05, 0.95, 'U-shape = wide spread\nat open/close\n(informed trading)',
                 transform=ax1.transAxes, fontsize=8, verticalalignment='top',
                 bbox=dict(boxstyle='round', facecolor='wheat', alpha=0.5))

    # -----------------------------------------------------------------------
    # Plot 2: Spread distribution histogram
    # -----------------------------------------------------------------------
    ax2 = axes[1]

    spreads = df['spread_bps'].dropna()
    spreads = spreads[spreads > 0]

    if len(spreads) > 0:
        p95 = np.percentile(spreads, 95)
        spreads_clipped = spreads[spreads <= p95 * 2]

        n_bins = min(100, len(spreads_clipped) // 10 + 10)
        ax2.hist(spreads_clipped, bins=n_bins, color='steelblue', alpha=0.7,
                 edgecolor='white', linewidth=0.5, density=True)

        # Overlay vertical lines for percentiles
        for pct, color, lbl in [(50, 'orange', 'Median'), (95, 'red', 'P95')]:
            val = np.percentile(spreads, pct)
            ax2.axvline(val, color=color, linestyle='--', linewidth=1.5,
                        label=f'{lbl}: {val:.2f} bps')

        ax2.set_xlabel('Spread (basis points)', fontsize=11)
        ax2.set_ylabel('Density', fontsize=11)
        ax2.set_title('Spread Distribution\n(heavy tail expected)', fontsize=11)
        ax2.legend(fontsize=9)
        ax2.grid(True, alpha=0.3)

        # Summary stats
        stats_text = (f'n = {len(spreads):,}\n'
                      f'Mean = {spreads.mean():.3f} bps\n'
                      f'Median = {spreads.median():.3f} bps\n'
                      f'Std = {spreads.std():.3f} bps')
        ax2.text(0.65, 0.95, stats_text, transform=ax2.transAxes, fontsize=9,
                 verticalalignment='top',
                 bbox=dict(boxstyle='round', facecolor='lightyellow', alpha=0.8))

    plt.tight_layout()
    plt.savefig(args.output, dpi=150, bbox_inches='tight')
    print(f"Saved: {args.output}")


if __name__ == '__main__':
    main()
