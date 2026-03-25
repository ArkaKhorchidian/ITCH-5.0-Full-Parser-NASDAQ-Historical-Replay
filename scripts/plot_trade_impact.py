#!/usr/bin/env python3
"""
scripts/plot_trade_impact.py
Price impact of trades by size bucket, compared to Almgren-Chriss model.

Shows the empirical concave (sqrt) relationship between trade size and price
impact. This is a well-known result in market microstructure (Almgren et al.,
2005) and can be compared to the market-impact-model repo predictions.

Usage:
    python3 scripts/plot_trade_impact.py <trades_csv> [--symbol SYM] [--output fig.png]
    python3 scripts/plot_trade_impact.py <trades_csv> --model-eta 0.1 --model-gamma 0.1

Input CSV format (from replay --trades):
    timestamp_ns,match_number,side,shares,price,pre_trade_mid_x2,impact_bps,signed_flow
"""

import argparse
import sys
import os
import numpy as np
import pandas as pd
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
from scipy import stats


def almgren_chriss_impact(shares, daily_volume, eta, sigma, T=1.0):
    """
    Simplified Almgren-Chriss temporary impact:
    h(v) ≈ eta * sigma * sqrt(v / ADV)
    where v = trade size, ADV = average daily volume
    Returns impact in bps (approximate)
    """
    return eta * sigma * np.sqrt(shares / daily_volume) * 10000.0


def main():
    parser = argparse.ArgumentParser(description='Plot price impact by trade size')
    parser.add_argument('trades_csv', help='Trades CSV from replay tool')
    parser.add_argument('--symbol', default='', help='Symbol name')
    parser.add_argument('--output', default='trade_impact.png', help='Output PNG')
    parser.add_argument('--model-eta', type=float, default=None,
                        help='Almgren-Chriss eta parameter (optional)')
    parser.add_argument('--model-sigma', type=float, default=0.01,
                        help='Daily volatility (default: 1%%)')
    parser.add_argument('--adv', type=float, default=None,
                        help='Average daily volume in shares (optional)')
    args = parser.parse_args()

    if not os.path.exists(args.trades_csv):
        print(f"Error: {args.trades_csv} not found")
        sys.exit(1)

    print(f"Loading {args.trades_csv}...")
    df = pd.read_csv(args.trades_csv)
    print(f"  Loaded {len(df):,} trades")

    if df.empty:
        print("Error: empty CSV")
        sys.exit(1)

    df['abs_impact_bps'] = df['impact_bps'].abs()

    # -----------------------------------------------------------------------
    # Build size buckets
    # -----------------------------------------------------------------------
    size_buckets = [
        (1,     100,   '1-99'),
        (100,   500,   '100-499'),
        (500,   2000,  '500-1999'),
        (2000,  10000, '2000-9999'),
        (10000, 1e9,   '10000+'),
    ]

    bucket_data = []
    for lo, hi, label in size_buckets:
        mask = (df['shares'] >= lo) & (df['shares'] < hi)
        sub = df[mask]['abs_impact_bps']
        if len(sub) > 0:
            bucket_data.append({
                'label': label,
                'mid_size': np.sqrt(lo * min(hi, df['shares'].max())),
                'mean_impact': sub.mean(),
                'median_impact': sub.median(),
                'std_impact': sub.std(),
                'count': len(sub),
            })

    if not bucket_data:
        print("Error: no bucket data")
        sys.exit(1)

    bdf = pd.DataFrame(bucket_data)

    # -----------------------------------------------------------------------
    # Figure
    # -----------------------------------------------------------------------
    fig, axes = plt.subplots(1, 2, figsize=(14, 6))
    fig.suptitle(f'Price Impact Analysis — {args.symbol or "Symbol"}\n'
                 f'Source: NASDAQ TotalView-ITCH 5.0 (real exchange data)',
                 fontsize=13, fontweight='bold')

    # -----------------------------------------------------------------------
    # Plot 1: Impact by size bucket (bar chart)
    # -----------------------------------------------------------------------
    ax1 = axes[0]
    x = np.arange(len(bdf))
    bars = ax1.bar(x, bdf['mean_impact'], color='steelblue', alpha=0.8,
                   yerr=bdf['std_impact'] / np.sqrt(bdf['count']),
                   capsize=5, error_kw={'elinewidth': 1.5})

    # Add count labels on bars
    for bar, row in zip(bars, bdf.itertuples()):
        ax1.text(bar.get_x() + bar.get_width()/2, bar.get_height() + 0.1,
                 f'n={row.count}', ha='center', va='bottom', fontsize=8)

    ax1.set_xticks(x)
    ax1.set_xticklabels(bdf['label'], rotation=15, fontsize=9)
    ax1.set_ylabel('Mean |Price Impact| (bps)', fontsize=11)
    ax1.set_xlabel('Trade Size (shares)', fontsize=11)
    ax1.set_title('Price Impact by Trade Size Bucket\n(concave relationship expected)',
                  fontsize=11)
    ax1.grid(True, alpha=0.3, axis='y')

    # -----------------------------------------------------------------------
    # Plot 2: Impact vs size scatter + sqrt fit
    # -----------------------------------------------------------------------
    ax2 = axes[1]

    # Filter to trades with non-zero impact and reasonable size
    valid = df[(df['abs_impact_bps'] > 0) &
               (df['shares'] > 0) &
               (df['shares'] < df['shares'].quantile(0.99))]

    if len(valid) > 100:
        # Sample for plotting (avoid overplotting)
        sample = valid.sample(min(5000, len(valid)), random_state=42)
        ax2.scatter(sample['shares'], sample['abs_impact_bps'],
                    alpha=0.1, s=3, color='gray', label='Individual trades')

    # Bucket means
    ax2.scatter(bdf['mid_size'], bdf['mean_impact'],
                color='steelblue', s=100, zorder=5, label='Bucket mean')
    ax2.plot(bdf['mid_size'], bdf['mean_impact'],
             color='steelblue', linewidth=2, zorder=4)

    # Sqrt fit
    if len(bdf) >= 3:
        x_fit = np.linspace(bdf['mid_size'].min(), bdf['mid_size'].max() * 2, 200)
        try:
            # Fit: impact = a * sqrt(shares) + b
            popt = np.polyfit(np.sqrt(bdf['mid_size']), bdf['mean_impact'], 1)
            y_fit = popt[0] * np.sqrt(x_fit) + popt[1]
            ax2.plot(x_fit, y_fit, 'r--', linewidth=1.5,
                     label=f'√-fit: {popt[0]:.4f}·√shares + {popt[1]:.2f}')
        except Exception:
            pass

    # Almgren-Chriss model overlay (if parameters provided)
    if args.model_eta is not None and args.adv is not None:
        x_ac = np.linspace(1, valid['shares'].max() if len(valid) > 0 else 1e5, 200)
        y_ac = almgren_chriss_impact(x_ac, args.adv, args.model_eta, args.model_sigma)
        ax2.plot(x_ac, y_ac, 'g-', linewidth=1.5,
                 label=f'Almgren-Chriss (η={args.model_eta})')

    ax2.set_xscale('log')
    ax2.set_yscale('log')
    ax2.set_xlabel('Trade Size (shares, log scale)', fontsize=11)
    ax2.set_ylabel('|Price Impact| (bps, log scale)', fontsize=11)
    ax2.set_title('Price Impact vs Trade Size\n(power-law / sqrt relationship)',
                  fontsize=11)
    ax2.legend(fontsize=9)
    ax2.grid(True, alpha=0.3, which='both')

    plt.tight_layout()
    plt.savefig(args.output, dpi=150, bbox_inches='tight')
    print(f"Saved: {args.output}")

    # Summary
    print(f"\nSummary:")
    print(bdf[['label', 'mean_impact', 'median_impact', 'count']].to_string(index=False))


if __name__ == '__main__':
    main()
