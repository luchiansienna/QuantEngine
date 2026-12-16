#include "strategies.h"
#include "replay_csv.h"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <vector>
#include <limits>
#include <string>

#ifdef QUANT_WITH_IBKR
int runIbkr(const std::string& symbol, int port);
int runPaper(const std::string& account, bool checkOnly, const std::string& symbol);
#endif

int runDailyReplay(const char* prices, const char* calendar, bool takeProfitOnly);

int runPortfolioReplay(const char* prices, const char* filings, const char* from, const char* through, const char* yieldPath);

namespace {
struct PaperPosition {
    int shares = 0;
    int target = 0;
    int fills = 0;
    double cash = 0;
    double fees = 0;

    void fillAt(double price, double feePerOrder = 0, double slippageBps = 0) {
        const int traded = target - shares;
        if (traded != 0) {
            const double slippage = price * slippageBps / 10000;
            cash -= traded * price + std::abs(traded) * slippage;
            fees += feePerOrder;
            shares = target;
            ++fills;
        }
    }
};

struct HistoricalBar {
    double open;
    double close;
};

int runHistoricalReplay(const char* path, const char* fee, const char* slippage, const char* gap, bool inverseMomentum) {
    try {
        const double feePerOrder = parseNumber(fee, 0);
        const double slippageBps = parseNumber(slippage, 0);
        const double gapBps = parseNumber(gap, 0);
        if (slippageBps >= 10000) {
            throw std::runtime_error("slippage must be less than 10000 basis points");
        }
        std::ifstream input(path);
        std::string row;
        if (!std::getline(input, row)) {
            throw std::runtime_error("cannot read the CSV header");
        }
        if (row.compare(0, 3, "\xEF\xBB\xBF") == 0) {
            row.erase(0, 3);
        }
        auto headers = csvFields(row);
        for (auto& header : headers) {
            for (auto& character : header) {
                if (character >= 'A' && character <= 'Z') {
                    character = static_cast<char>(character + ('a' - 'A'));
                }
            }
        }
        const auto close = std::find(headers.begin(), headers.end(), "close");
        if (close == headers.end()) {
            throw std::runtime_error("CSV must have a Close column");
        }
        const auto open = std::find(headers.begin(), headers.end(), "open");
        const auto closeIndex = static_cast<std::size_t>(close - headers.begin());
        const auto openIndex = open == headers.end() ? closeIndex
            : static_cast<std::size_t>(open - headers.begin());

        std::vector<HistoricalBar> bars;
        std::size_t lineNumber = 1;
        while (std::getline(input, row)) {
            ++lineNumber;
            if (row.find_first_not_of(" \t\r") == std::string::npos) {
                continue;
            }
            const auto fields = csvFields(row);
            try {
                const double openPrice = parseNumber(fields.at(openIndex), 0);
                const double closePrice = parseNumber(fields.at(closeIndex), 0);
                if (openPrice == 0 || closePrice == 0) {
                    throw std::runtime_error("prices must be positive");
                }
                bars.push_back({openPrice, closePrice});
            } catch (const std::exception&) {
                throw std::runtime_error("invalid opening or closing price on CSV line " + std::to_string(lineNumber));
            }
        }
        if (input.bad() || bars.size() < 6) {
            throw std::runtime_error("a readable CSV with at least six prices is required");
        }

        Strategies strategies;
        PaperPosition momentum;
        PaperPosition reversion;
        for (const auto& bar : bars) {
            momentum.fillAt(bar.open, feePerOrder, slippageBps);
            reversion.fillAt(bar.open, feePerOrder, slippageBps);
            if (const auto signals = strategies.update(bar.close)) {
                if (std::abs(signals->movingAverageGapBps) >= gapBps) {
                    momentum.target = inverseMomentum ? -signals->momentum : signals->momentum;
                }
                reversion.target = signals->meanReversion;
            }
        }
        for (auto* position : {&momentum, &reversion}) {
            position->target = 0;
            position->fillAt(bars.back().close, feePerOrder, slippageBps);
        }

        std::cout << "Historical replay | " << bars.size() << " observations | fill at next "
                  << (open == headers.end() ? "close" : "open") << " | max 1 share per strategy\n"
                  << std::fixed << std::setprecision(2);
        const auto printResult = [](const char* name, const PaperPosition& position) {
            std::cout << name << " | fills: " << position.fills
                      << " | P&L before commissions: $" << position.cash
                      << " | commissions: $" << position.fees
                      << " | net P&L: $" << position.cash - position.fees << '\n';
        };
        printResult(inverseMomentum ? "Inverse momentum" : "Momentum", momentum);
        printResult("Mean reversion", reversion);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Historical replay: " << error.what() << '\n';
        return 2;
    }
}

int runMinuteReplay() {
    Strategies strategies;
    PaperPosition momentum;
    PaperPosition reversion;

    for (int second = 0; second <= 60; ++second) {
        const int phase = second % 20;
        const double price = 100.0 + 0.4 * (phase <= 10 ? phase : 20 - phase)
            + 0.015 * second;
        if (second == 60) {
            momentum.target = 0;
            reversion.target = 0;
        }
        momentum.fillAt(price);
        reversion.fillAt(price);
        if (second == 60) {
            break;
        }
        if (const auto signals = strategies.update(price)) {
            momentum.target = signals->momentum;
            reversion.target = signals->meanReversion;
        }
    }

    std::cout << "60-second synthetic replay | position limit: 1 share per strategy\n"
              << std::fixed << std::setprecision(2) << std::showpos
              << "Momentum gross P&L (USD): " << momentum.cash
              << std::noshowpos << " | fills: " << momentum.fills << '\n'
              << std::showpos << "Mean reversion gross P&L (USD): " << reversion.cash
              << std::noshowpos << " | fills: " << reversion.fills << '\n';
    return 0;
}
}

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "";
    Strategies strategies;
    if ((argc == 6 || argc == 7) && mode == "--portfolio") {
        return runPortfolioReplay(argv[2], argv[3], argv[4], argv[5], argc == 7 ? argv[6] : nullptr);
    }
    if (argc == 4 && (mode == "--daily-strategies" || mode == "--take-profit")) {
        return runDailyReplay(argv[2], argv[3], mode == "--take-profit");
    }
    if (argc >= 3 && argc <= 6 && (mode == "--history" || mode == "--history-inverse")) {
        return runHistoricalReplay(argv[2], argc >= 4 ? argv[3] : "0", argc >= 5 ? argv[4] : "0", argc == 6 ? argv[5] : "0", mode == "--history-inverse");
    }
    if (argc == 2 && mode == "--minute-replay") {
        return runMinuteReplay();
    }
    if (argc == 2 && mode == "--self-test") {
        for (double price : {100.0, 101.0, 102.0, 103.0}) {
            if (strategies.update(price)) {
                return 1;
            }
        }
        if (strategies.update(std::numeric_limits<double>::quiet_NaN())) {
            return 1;
        }
        const auto rising = strategies.update(104.0);
        const auto falling = strategies.update(90.0);
        return rising && rising->momentum == 1 && rising->meanReversion == -1
            && falling && falling->momentum == -1 && falling->meanReversion == 1 ? 0 : 1;
    }
    if (argc == 2 && mode == "--demo") {
        for (double price : {100.0, 101.0, 102.0, 103.0, 104.0, 90.0, 99.0}) {
            printSignals(strategies, price);
        }
        return 0;
    }
#ifdef QUANT_WITH_IBKR
    if (argc == 3 && (mode == "--paper-spy" || mode == "--paper-check" || mode == "--paper-aapl" || mode == "--paper-check-aapl")) {
        return runPaper(argv[2], mode == "--paper-check" || mode == "--paper-check-aapl", mode == "--paper-aapl" || mode == "--paper-check-aapl" ? "AAPL" : "SPY");
    }
    if (argc == 4 && mode == "--ibkr") {
        const std::string broker = argv[3];
        if (broker == "tws" || broker == "gateway") {
            return runIbkr(argv[2], broker == "tws" ? 7497 : 4002);
        }
    }
#else
    if (mode == "--ibkr") {
        std::cerr << "Rebuild with the IBKR C++ SDK to use broker market data.\n";
        return 2;
    }
#endif
    std::cerr << "Usage: QuantIbkrExample --demo | --minute-replay | --history|--history-inverse CSV [FEE_PER_ORDER_USD] [SLIPPAGE_BPS] [MOMENTUM_GAP_BPS] | --daily-strategies CSV CALENDAR | --take-profit CSV CALENDAR | --portfolio PRICES FILINGS FROM THROUGH [FCF_YIELDS] | --self-test | --ibkr SYMBOL tws|gateway | --paper-spy ACCOUNT | --paper-check ACCOUNT | --paper-aapl ACCOUNT | --paper-check-aapl ACCOUNT\n";
    return 2;
}
