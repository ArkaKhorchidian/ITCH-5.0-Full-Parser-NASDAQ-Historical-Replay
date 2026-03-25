#!/usr/bin/env python3
"""
scripts/plot_depth.py
Queue depth heatmap over the trading day.

Shows how liquidity at each price level evolves throughout the day.
Expected patterns:
  - Depth drops sharply at market open (uncertainty)
  - Migrates toward mid-price as day progresses
  - Drops again near close

Usage:
    python3 scripts/plot_depth.py <depth_csv> [--symbol SYM] [--output fig.png]

Input CSV format (from replay --depth):
    timestamp_ns,mid_price_x2,level,side,price_offset_bps,qty,order_count
"""

import argparse
import sys
import os
import numpy as np
import pandas as pd
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
from matplotlib.colors import LogNorm


def main():
    parser = argparse.ArgumentParser(description='Plot ITCH depth heatmap')
    parser.add_argument('depth_csv', help='Depth CSV from replay tool')
    parser.add_argument('--symbol', default='', help='Symbol name')
    parser.add_argument('--output', default='depth_heatmap.png', help='Output PNG')
    parser.add_argument('--max-levels', type=int, default=5, help='Max price levels')
    parser.add_argument('--side', choices=['B', 'S', 'both'], default='both',
                        help='Which side to plot (default: both)')
    args = parser.parse_args()

    if not os.path.exists(args.depth_csv):
        print(f"Error: {args.depth_csv} not found")
        sys.exit(1)

    print(f"Loading {args.depth_csv}...")
    df = pd.read_csv(args.depth_csv)
    print(f"  Loaded {len(df):,} depth rows")

    if df.empty:
        print("Error: empty CSV")
        sys.exit(1)

    # Filter to core hours and requested levels
    market_open_ns  = 9 * 3600 * int(1e9) + 30 * 60 * int(1e9)
    market_close_ns = 16 * 3600 * int(1e9)
    df = df[(df['timestamp_ns'] >= market_open_ns) &
            (df['timestamp_ns'] < market_close_ns)]
    df = df[df['level'] <= args.max_levels]

    # Convert timestamp to hours
    df['hour'] = df['timestamp_ns'] / (3600 * 1e9)

    # -----------------------------------------------------------------------
    # Build pivot for heatmap: x=time, y=level+side, color=qty
    # -----------------------------------------------------------------------
    n_plots = 2 if args.side == 'both' else 1
    fig, axes = plt.subplots(1, n_plots, figsize=(14 if n_plots == 2 else 8, 6))
    if n_plots == 1:
        axes = [axes]

    fig.suptitle(f'Order Book Depth Heatmap — {args.symbol or "Symbol"}\n'
                 f'Source: NASDAQ TotalView-ITCH 5.0 (real exchange data)',
                 fontsize=13, fontweight='bold')

    sides = []
    if args.side in ('B', 'both'): sides.append(('B', 'Bid', 'Blues', axes[0]))
    if args.side in ('S', 'both'): sides.append(('S', 'Ask', 'Reds', axes[-1]))

    for side_code, side_label, cmap, ax in sides:
        side_df = df[df['side'] == side_code].copy()

        if side_df.empty:
            ax.text(0.5, 0.5, f'No {side_label} data', transform=ax.transAxes,
                    ha='center', va='center')
            continue

        # Bin time into 5-minute buckets
        bucket_min = 5
        side_df['time_bucket'] = (side_df['hour'] * 60 // bucket_min) * bucket_min / 60

        # Pivot: rows=level, cols=time_bucket
        pivot = side_df.pivot_table(values='qty', index='level',
                                     columns='time_bucket', aggfunc='mean')

        if pivot.empty:
            continue

        # Plot heatmap
        levels = pivot.index.values
        times  = pivot.columns.values

        im = ax.pcolormesh(times, levels, pivot.values,
                            cmap=cmap, shading='auto',
                            norm=LogNorm(vmin=max(1, pivot.values[pivot.values > 0].min()),
                                         vmax=pivot.values.max()))
        plt.colorbar(im, ax=ax, label='Shares (log scale)')

        ax.set_xlabel('Time of Day (hours)', fontsize=11)
        ax.set_ylabel('Price Level (1=best)', fontsize=11)
        ax.set_title(f'{side_label} Side Depth', fontsize=11)
        ax.set_xlim([9.5, 16.0])
        ax.set_yticks(levels)
        ax.yaxis.set_tick_params(which='both', left=True)

        # Mark key times
        for t, lbl in [(9.5, 'Open'), (12.0, 'Noon'), (15.5, 'Close')]:
            ax.axvline(t, color='yellow', linestyle='--', alpha=0.5, linewidth=0.8)

    plt.tight_layout()
    plt.savefig(args.output, dpi=150, bbox_inches='tight')
    print(f"Saved: {args.output}")


if __name__ == '__main__':
    main()
