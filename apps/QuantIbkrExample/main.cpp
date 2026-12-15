#include "strategies.h"

#include <iomanip>
#include <limits>
#include <string>

#ifdef QUANT_WITH_IBKR
int runIbkr(const std::string& symbol, int port);
int runPaper(const std::string& account, bool checkOnly, const std::string& symbol);
#endif

namespace {
struct PaperPosition {
    int shares = 0;
    int target = 0;
    int fills = 0;
    double cash = 0;

    void fillAt(double price) {
        const int traded = target - shares;
        if (traded != 0) {
            cash -= traded * price;
            shares = target;
            ++fills;
        }
    }
};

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
    std::cerr << "Usage: QuantIbkrExample --demo | --minute-replay | --self-test | --ibkr SYMBOL tws|gateway | --paper-spy ACCOUNT | --paper-check ACCOUNT | --paper-aapl ACCOUNT | --paper-check-aapl ACCOUNT\n";
    return 2;
}
