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
