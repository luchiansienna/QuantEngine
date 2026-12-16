# QuantIbkrExample

Build the offline executable with CMake from this directory or use the existing QuantEngine CMake configuration. Historical modes work without Trader Workstation.

## Historical intraday replay

```powershell
QuantIbkrExample.exe --history AAPL-1m.csv 0.35 0 5
QuantIbkrExample.exe --history-inverse AAPL-1m.csv 0.35 0 5
```

The optional arguments are USD commission per order, slippage in basis points and minimum moving-average gap in basis points. Supply a CSV sorted oldest first with a Close column and optionally Open. The signals use the two- and five-observation moving averages and the existing mean-reversion rule. Positions close at the final observation.

## Daily backtests

```powershell
QuantIbkrExample.exe --daily-strategies AAPL-daily.csv SPY-daily.csv
QuantIbkrExample.exe --take-profit AAPL-daily.csv SPY-daily.csv
```

Both files require Date, Open, High and Close columns with one row per session, sorted by date. Dates use YYYY-MM-DD. The calendar file defines monthly entry sessions and the observation cutoff. Supply a complete leading month if you want its first session considered, since the replay skips the calendar file's opening month.

- **Daily strategies** compares buy-and-hold, the 200-day trend filter, the 55/20-day breakout, and a 10% pullback from the trailing 60-close peak. The pullback exits upon recovery to the peak recorded at entry. All four rules use the same monthly trials with at least 200 preceding bars and enough follow-up for both one- and two-year comparisons. Each trial starts with $1,000 and trades at most one share. Signals formed at a close execute at the next open.
- **Take profit** compares 25%, 50%, and 100% targets with buy-and-hold on all eligible monthly entries for each horizon. It buys one share at the entry open and models a resting sell limit using the daily high. A gap above the target fills at that day's open. Average returns use the entry price as the denominator.

Both daily modes charge $0.35 per filled order and close any remaining position on the last trading day at or before each anniversary. Results exclude dividends and slippage. Monthly trials overlap and are evaluated independently. Use watchlist.txt for the symbols used in the research runs.

## Monthly portfolio replay

```powershell
QuantIbkrExample.exe --portfolio prices.csv filings.csv 2025-01-02 2026-12-14
```

The command reports net return, ending value, maximum daily drawdown, filled orders, and commissions for the five watchlist portfolios and the SPY benchmark.

- The prices CSV header is `symbol,date,open,close`. Supply the watchlist stocks and SPY with positive USD prices adjusted consistently for splits and dividends. SPY defines the trading calendar. Supply at least 200 preceding closes for stocks you want eligible for the trend filter at the start. Earlier prices warm up the filter.
- The filings CSV header is `symbol,period_end,filed,accession,revenue_growth,operating_margin,fcf_margin,lower_dilution`. Each row represents one point-in-time annual snapshot with four ratios expressed as fractions. Higher is better for all four factors. Lower dilution is one minus current diluted share count divided by the comparable prior-year count. Leave issuers with unavailable or noncomparable factors out of the filings file. Their prices can still enter both watchlist portfolios.
- Each portfolio begins with $10,000. The monthly rebalance occurs at the open on the first SPY session of each month. For each issuer, rankings use the latest fiscal period available in the supplied data, with its latest filing date strictly before the rebalance. Fiscal periods older than 550 days are excluded. The four factors are equally weighted and ties use alphabetical ticker order.
- The trend filter requires the prior close to be above the average of the prior 200 closes. Qualified stocks get equal dollar weights. When no stock qualifies, the portfolio holds cash. SPY is bought once and held until the end.
- The model uses fractional shares, $0.35 per filled order, and zero slippage. It liquidates at the final SPY session close and charges the exit commissions.

The executable reads local CSVs. Filing retrieval, taxonomy mapping, and point-in-time normalization happen upstream.

### Optional free cash flow yield

Pass a fifth portfolio input after the end date to add the two valuation variants.

```powershell
QuantIbkrExample.exe --portfolio prices.csv filings.csv 2025-01-02 2026-12-14 fcf-yields.csv
```

The extra CSV header is `symbol,rebalance_date,fcf_yield`. Supply the ratio as a fraction using information available before that session opens. The replay weights the four original factors and free cash flow yield at 20% each. It ranks available yields among the same fundamentally eligible stocks and uses a neutral midpoint when a yield is missing. The original portfolio results remain in the output.

The research replay uses annual operating cash flow less capex divided by prior close times the reported diluted weighted-average share count. The count is aligned with the price split basis, and non-USD cash flow is converted using earlier FX closes. This approximates equity value using filed diluted shares. A data provider can supply a yield computed using historical shares outstanding instead.
