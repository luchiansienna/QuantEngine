#include "replay_csv.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>

namespace {
constexpr double orderFee = 0.35;
constexpr double startingCash = 1000;

struct Bar {
    std::string date;
    double open;
    double high;
    double close;
};

struct Rules {
    double close;
    double average;
    double breakout;
    double exitLow;
    double recentPeak;
};

enum class Rule { hold, trend, breakout, pullback };

struct Trial {
    double net;
    int orders;
};

struct Result {
    int entries = 0;
    int traded = 0;
    int orders = 0;
    int hits = 0;
    double net = 0;
    double returns = 0;

    void add(Trial trial, double basis) {
        ++entries;
        traded += trial.orders > 0;
        orders += trial.orders;
        net += trial.net;
        returns += trial.net / basis;
    }

    void print(const char* name, int years) const {
        std::cout << name << " | years=" << years << " | entries=" << entries
                  << " | traded=" << traded << " | orders=" << orders << " | hits=" << hits
                  << std::fixed << std::setprecision(4) << " | total net USD=" << net;
        if (entries > 0) {
            std::cout << " | average net USD=" << net / entries
                      << " | average return pct=" << 100 * returns / entries;
        }
        std::cout << '\n';
    }
};

bool leap(int year) {
    return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

bool validDate(const std::string& value) {
    if (value.size() != 10 || value[4] != '-' || value[7] != '-' ||
        (value.substr(0, 4) + value.substr(5, 2) + value.substr(8, 2))
            .find_first_not_of("0123456789") != std::string::npos) {
        return false;
    }
    const int year = std::stoi(value.substr(0, 4));
    const int month = std::stoi(value.substr(5, 2));
    const int day = std::stoi(value.substr(8, 2));
    const std::array<int, 12> days{31, 28 + leap(year), 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return year >= 1900 && month >= 1 && month <= 12 && day >= 1 && day <= days[month - 1];
}

std::string anniversary(const std::string& date, int years) {
    const int year = std::stoi(date.substr(0, 4)) + years;
    return std::to_string(year) + (date.substr(4) == "-02-29" && !leap(year) ? "-02-28" : date.substr(4));
}

std::vector<Bar> readBars(const char* path) {
    std::ifstream input(path);
    std::string line;
    if (!std::getline(input, line)) {
        throw std::runtime_error("Cannot read daily CSV");
    }
    if (line.compare(0, 3, "\xEF\xBB\xBF") == 0) {
        line.erase(0, 3);
    }
    auto header = csvFields(line);
    for (auto& field : header) {
        for (auto& character : field) {
            if (character >= 'A' && character <= 'Z') {
                character = static_cast<char>(character + ('a' - 'A'));
            }
        }
    }
    const auto index = [&](const std::string& key) {
        const auto it = std::find(header.begin(), header.end(), key);
        if (it == header.end()) {
            throw std::runtime_error("Daily CSV requires Date, Open, High, and Close");
        }
        return static_cast<std::size_t>(it - header.begin());
    };
    const auto date = index("date"), open = index("open"), high = index("high"), close = index("close");
    std::vector<Bar> bars;
    std::size_t lineNumber = 1;
    while (std::getline(input, line)) {
        ++lineNumber;
        if (line.find_first_not_of(" \t\r") == std::string::npos) {
            continue;
        }
        const auto fields = csvFields(line);
        try {
            Bar bar{fields.at(date), parseNumber(fields.at(open), 0),
                    parseNumber(fields.at(high), 0), parseNumber(fields.at(close), 0)};
            if (!validDate(bar.date) || (!bars.empty() && bar.date <= bars.back().date)
                || bar.open <= 0 || bar.close <= 0 || bar.high < std::max(bar.open, bar.close)) {
                throw std::runtime_error("Invalid bar");
            }
            bars.push_back(bar);
        } catch (const std::exception&) {
            throw std::runtime_error("Invalid or out-of-order daily bar on CSV line " + std::to_string(lineNumber));
        }
    }
    if (input.bad() || bars.empty()) {
        throw std::runtime_error("No readable daily bars");
    }
    return bars;
}

std::vector<Rules> indicators(const std::vector<Bar>& bars) {
    std::vector<Rules> result(bars.size());
    const auto byClose = [](const Bar& a, const Bar& b) { return a.close < b.close; };
    for (std::size_t i = 199; i < bars.size(); ++i) {
        const auto day = bars.begin() + i;
        const double sum = std::accumulate(day - 199, day + 1, 0.0,
            [](double total, const Bar& bar) { return total + bar.close; });
        result[i] = {day->close, sum / 200,
            std::max_element(day - 55, day, byClose)->close,
            std::min_element(day - 20, day, byClose)->close,
            std::max_element(day - 59, day + 1, byClose)->close};
    }
    return result;
}

bool nextPosition(Rule rule, bool held, const Rules& signal, double recovery) {
    switch (rule) {
        case Rule::hold: return true;
        case Rule::trend: return signal.close > signal.average;
        case Rule::breakout: return held ? signal.close >= signal.exitLow : signal.close > signal.breakout;
        case Rule::pullback: return held ? signal.close < recovery : signal.close <= signal.recentPeak * 0.90;
    }
    return false;
}

Trial tradeDaily(const std::vector<Bar>& bars, const std::vector<Rules>& rules,
                 std::size_t start, std::size_t end, Rule rule) {
    double cash = startingCash;
    double recovery = 0;
    bool held = false;
    int orders = 0;
    for (auto i = start; i <= end; ++i) {
        const auto& signal = rules[i - 1];
        const bool target = nextPosition(rule, held, signal, recovery);
        if (target == held || (target && bars[i].open + orderFee > cash)) {
            continue;
        }
        cash += (target ? -bars[i].open : bars[i].open) - orderFee;
        held = target;
        ++orders;
        if (held && rule == Rule::pullback) {
            recovery = signal.recentPeak;
        }
    }
    if (held) {
        cash += bars[end].close - orderFee;
        ++orders;
    }
    return {cash - startingCash, orders};
}

void takeProfit(const std::vector<Bar>& bars, std::size_t start, std::size_t end, double target, Result& result) {
    const double paid = bars[start].open;
    const double limit = std::ceil(paid * (1 + target) * 100 - 1e-9) / 100;
    if (target > 0) {
        for (auto i = start; i <= end; ++i) {
            if (bars[i].high >= limit) {
                ++result.hits;
                result.add({std::max(limit, bars[i].open) - paid - 2 * orderFee, 2}, paid);
                return;
            }
        }
    }
    result.add({bars[end].close - paid - 2 * orderFee, 2}, paid);
}
}

int runDailyReplay(const char* prices, const char* calendar, bool takeProfitOnly) {
    try {
        const auto bars = readBars(prices);
        const auto market = readBars(calendar);
        const auto rules = takeProfitOnly ? std::vector<Rules>{} : indicators(bars);
        const auto last = std::min(market.back().date, bars.back().date);
        std::vector<std::string> entries;
        for (std::size_t i = 1; i < market.size(); ++i) {
            if (market[i].date.compare(0, 7, market[i - 1].date, 0, 7) != 0) {
                entries.push_back(market[i].date);
            }
        }
        const std::array<Rule, 4> modes{Rule::hold, Rule::trend, Rule::breakout, Rule::pullback};
        const std::array<double, 4> targets{0, 0.25, 0.50, 1.00};
        const std::array<const char*, 4> dailyNames{"Buy and hold", "200-day trend", "55/20 breakout", "10% pullback"};
        const std::array<const char*, 4> targetNames{"Buy and hold", "25% take profit", "50% take profit", "100% take profit"};
        for (int years : {1, 2}) {
            std::array<Result, 4> results{};
            for (std::size_t i = takeProfitOnly ? 0 : 200; i < bars.size(); ++i) {
                const auto& date = bars[i].date;
                if (!std::binary_search(entries.begin(), entries.end(), date) ||
                    anniversary(date, takeProfitOnly ? years : 2) > last) {
                    continue;
                }
                const auto due = anniversary(date, years);
                const auto firstAfter = std::upper_bound(bars.begin(), bars.end(), due,
                    [](const std::string& value, const Bar& bar) { return value < bar.date; });
                const auto end = static_cast<std::size_t>(firstAfter - bars.begin() - 1);
                for (std::size_t j = 0; j < results.size(); ++j) {
                    if (takeProfitOnly) {
                        takeProfit(bars, i, end, targets[j], results[j]);
                    } else {
                        results[j].add(tradeDaily(bars, rules, i, end, modes[j]), startingCash);
                    }
                }
            }
            for (std::size_t j = 0; j < results.size(); ++j) {
                results[j].print(takeProfitOnly ? targetNames[j] : dailyNames[j], years);
            }
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Daily replay: " << error.what() << '\n';
        return 2;
    }
}
