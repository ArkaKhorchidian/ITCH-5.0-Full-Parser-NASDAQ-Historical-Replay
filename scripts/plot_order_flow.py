#!/usr/bin/env python3
"""
scripts/plot_order_flow.py
Order arrival rate, cancel rate, and trade rate over the trading day.

Shows intraday seasonality of market activity:
  - High activity at open and close (institutional execution windows)
  - Lower midday activity
  - High cancel-to-trade ratio throughout (typical in HFT-dominated markets)

Usage:
    python3 scripts/plot_order_flow.py <flow_csv> [--symbol SYM] [--output fig.png]

Input CSV format (from replay --flow):
    timestamp_ns,bucket_duration_ns,add_count,cancel_count,delete_count,
    replace_count,execute_count,add_volume,cancel_volume,execute_volume,
    add_rate,cancel_rate,execute_rate,toi
"""

import argparse
import sys
import os
import numpy as np
import pandas as pd
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt


def main():
    parser = argparse.ArgumentParser(description='Plot ITCH order flow analytics')
    parser.add_argument('flow_csv', help='Order flow CSV from replay tool')
    parser.add_argument('--symbol', default='', help='Symbol name')
    parser.add_argument('--output', default='order_flow.png', help='Output PNG')
    args = parser.parse_args()

    if not os.path.exists(args.flow_csv):
        print(f"Error: {args.flow_csv} not found")
        sys.exit(1)

    print(f"Loading {args.flow_csv}...")
    df = pd.read_csv(args.flow_csv)
    print(f"  Loaded {len(df):,} time buckets")

    if df.empty:
        print("Error: empty CSV")
        sys.exit(1)

    # Convert timestamp to hours
    df['hour'] = df['timestamp_ns'] / (3600 * 1e9)

    # Filter to core trading hours
    df = df[(df['hour'] >= 9.5) & (df['hour'] <= 16.0)]

    # -----------------------------------------------------------------------
    # Figure: 2x2 subplots
    # -----------------------------------------------------------------------
    fig, axes = plt.subplots(2, 2, figsize=(14, 10))
    fig.suptitle(f'Order Flow Analytics — {args.symbol or "Symbol"}\n'
                 f'Source: NASDAQ TotalView-ITCH 5.0 (real exchange data)',
                 fontsize=13, fontweight='bold')

    # -----------------------------------------------------------------------
    # Plot 1: Order arrival, cancel, and trade rates
    # -----------------------------------------------------------------------
    ax1 = axes[0, 0]
    ax1.plot(df['hour'], df['add_rate'], color='steelblue', linewidth=1.5,
             label='Order arrival rate (orders/s)', alpha=0.9)
    ax1.plot(df['hour'], df['cancel_rate'], color='darkorange', linewidth=1.5,
             label='Cancel rate (orders/s)', alpha=0.9)
    ax1.plot(df['hour'], df['execute_rate'], color='green', linewidth=1.5,
             label='Execute rate (trades/s)', alpha=0.9)

    ax1.axvline(9.5,  color='gray', linestyle=':', alpha=0.5)
    ax1.axvline(16.0, color='gray', linestyle=':', alpha=0.5)
    ax1.set_xlabel('Time of Day (hours)', fontsize=10)
    ax1.set_ylabel('Rate (events/second)', fontsize=10)
    ax1.set_title('Order Event Rates', fontsize=11)
    ax1.legend(fontsize=8)
    ax1.grid(True, alpha=0.3)
    ax1.set_xlim([9.5, 16.0])

    # -----------------------------------------------------------------------
    # Plot 2: Trade-to-Order ratio (TOI)
    # -----------------------------------------------------------------------
    ax2 = axes[0, 1]
    toi_pct = df['toi'] * 100
    ax2.fill_between(df['hour'], toi_pct, alpha=0.4, color='purple')
    ax2.plot(df['hour'], toi_pct, color='purple', linewidth=1.5, label='TOI (%)')

    # Reference lines
    ax2.axhline(5,  color='red', linestyle='--', alpha=0.5, label='TOI = 5% (HFT)')
    ax2.axhline(20, color='orange', linestyle='--', alpha=0.5, label='TOI = 20%')
    ax2.axvline(9.5,  color='gray', linestyle=':', alpha=0.5)
    ax2.axvline(16.0, color='gray', linestyle=':', alpha=0.5)

    ax2.set_xlabel('Time of Day (hours)', fontsize=10)
    ax2.set_ylabel('TOI = Executed / Ordered (%)', fontsize=10)
    ax2.set_title('Trade-to-Order Ratio (TOI)\nLow = high cancellation activity', fontsize=11)
    ax2.legend(fontsize=8)
    ax2.grid(True, alpha=0.3)
    ax2.set_xlim([9.5, 16.0])

    # -----------------------------------------------------------------------
    # Plot 3: Volume stacked bar (add, cancel, execute)
    # -----------------------------------------------------------------------
    ax3 = axes[1, 0]
    width = (df['hour'].max() - df['hour'].min()) / len(df) * 0.8
    ax3.bar(df['hour'], df['add_volume'],     width=width, color='steelblue', alpha=0.7, label='Added')
    ax3.bar(df['hour'], df['execute_volume'], width=width, bottom=0, color='green', alpha=0.8, label='Executed')

    ax3.set_xlabel('Time of Day (hours)', fontsize=10)
    ax3.set_ylabel('Shares', fontsize=10)
    ax3.set_title('Order Volume by Time\n(added vs executed)', fontsize=11)
    ax3.legend(fontsize=8)
    ax3.grid(True, alpha=0.3, axis='y')
    ax3.set_xlim([9.5, 16.0])

    # -----------------------------------------------------------------------
    # Plot 4: Cancel / Add ratio over time
    # -----------------------------------------------------------------------
    ax4 = axes[1, 1]
    total_cancel = df['cancel_count'] + df['delete_count'] + df['replace_count']
    cancel_ratio = total_cancel / (df['add_count'] + 1)  # +1 to avoid div-by-zero

    ax4.fill_between(df['hour'], cancel_ratio, alpha=0.4, color='red')
    ax4.plot(df['hour'], cancel_ratio, color='red', linewidth=1.5, label='Cancel/Add ratio')

    ax4.axhline(1.0, color='black', linestyle='--', alpha=0.3, label='Ratio = 1.0')
    ax4.axvline(9.5,  color='gray', linestyle=':', alpha=0.5)
    ax4.axvline(16.0, color='gray', linestyle=':', alpha=0.5)

    ax4.set_xlabel('Time of Day (hours)', fontsize=10)
    ax4.set_ylabel('Cancel Events / Add Events', fontsize=10)
    ax4.set_title('Cancellation Ratio\n(> 1 = more cancels than adds)', fontsize=11)
    ax4.legend(fontsize=8)
    ax4.grid(True, alpha=0.3)
    ax4.set_xlim([9.5, 16.0])

    plt.tight_layout()
    plt.savefig(args.output, dpi=150, bbox_inches='tight')
    print(f"Saved: {args.output}")

    # Summary statistics
    print(f"\nSession Summary:")
    print(f"  Total adds:       {df['add_count'].sum():>12,.0f}")
    print(f"  Total cancels:    {(df['cancel_count'] + df['delete_count']).sum():>12,.0f}")
    print(f"  Total executions: {df['execute_count'].sum():>12,.0f}")
    print(f"  Peak add rate:    {df['add_rate'].max():>12.1f} orders/s")
    print(f"  Peak exec rate:   {df['execute_rate'].max():>12.1f} trades/s")
    print(f"  Session TOI:      {(df['execute_volume'].sum() / max(df['add_volume'].sum(), 1) * 100):>12.2f}%")


if __name__ == '__main__':
    main()
