#include "replay_csv.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <numeric>
#include <set>
#include <tuple>
#include <limits>

namespace {
constexpr double capital = 10000;
constexpr double commission = 0.35;
constexpr std::size_t trendDays = 200;

struct Price { double open; double close; };
struct Snapshot {
    std::string periodEnd;
    std::string filed;
    std::string accession;
    std::array<double, 4> factors;
};
using History = std::map<std::string, Price>;
using Prices = std::map<std::string, History>;
using Filings = std::map<std::string, std::vector<Snapshot>>;
using Yields = std::map<std::pair<std::string, std::string>, double>;
using Picks = std::array<std::vector<std::string>, 8>;
using Rebalances = std::map<std::string, Picks>;

int daysBetween(const std::string& start, const std::string& end) {
    const auto serial = [](const std::string& d) {
        if (d.size() != 10 || d[4] != '-' || d[7] != '-' ||
            (d.substr(0, 4) + d.substr(5, 2) + d.substr(8, 2)).find_first_not_of("0123456789") != std::string::npos) {
            throw std::runtime_error("Expected an ISO date");
        }
        const int year = std::stoi(d.substr(0, 4));
        const int month = std::stoi(d.substr(5, 2));
        const int day = std::stoi(d.substr(8, 2));
        const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
        constexpr std::array<int, 12> offsets{0,31,59,90,120,151,181,212,243,273,304,334};
        constexpr std::array<int, 12> lengths{31,28,31,30,31,30,31,31,30,31,30,31};
        if (year < 1900 || month < 1 || month > 12 || day < 1 ||
            day > lengths[month-1] + (leap && month == 2)) {
            throw std::runtime_error("Invalid date " + d);
        }
        const int priorYears = year - 1;
        return 365 * priorYears + priorYears/4 - priorYears/100 + priorYears/400 +
            offsets[month-1] + day + (leap && month > 2);
    };
    return serial(end) - serial(start);
}

template <typename Consume>
void readRows(const char* path, const char* header, Consume consume) {
    std::ifstream input(path);
    std::string row;
    if (!std::getline(input, row) || csvFields(row) != csvFields(header)) {
        throw std::runtime_error(std::string("Unexpected CSV header in ") + path);
    }
    for (int line = 2; std::getline(input, row); ++line) {
        if (row.find_first_not_of(" \t\r") == std::string::npos) {
            continue;
        }
        try {
            consume(csvFields(row));
        } catch (const std::exception& error) {
            throw std::runtime_error(std::string(path) + ":" + std::to_string(line) + ": " + error.what());
        }
    }
    if (input.bad()) {
        throw std::runtime_error(std::string("Could not read ") + path);
    }
}

bool aboveTrend(const History& history, History::const_iterator open) {
    double sum = 0;
    auto bar = open;
    for (std::size_t i = 0; i < trendDays; ++i) {
        if (bar == history.begin()) {
            return false;
        }
        sum += (--bar)->second.close;
    }
    return std::prev(open)->second.close > sum / trendDays;
}

Rebalances select(const Prices& prices, const Filings& filings, const std::string& start,
                  const std::string& end, const Yields& yields) {
    Rebalances rebalances;
    const auto& calendar = prices.at("SPY");
    for (auto day = std::next(calendar.begin()); day != calendar.end() && day->first <= end; ++day) {
        const auto& date = day->first;
        if (date < start || date.compare(0, 7, std::prev(day)->first, 0, 7) == 0) {
            continue;
        }
        auto& picks = rebalances[date];
        picks[5] = {"SPY"};
        std::map<std::string, const Snapshot*> known;
        std::set<std::string> inTrend;
        for (const auto& [symbol, history] : prices) {
            const auto bar = history.find(date);
            if (symbol == "SPY" || bar == history.end()) {
                continue;
            }
            picks[4].push_back(symbol);
            if (aboveTrend(history, bar)) {
                picks[3].push_back(symbol);
                inTrend.insert(symbol);
            }
            if (const auto reports = filings.find(symbol); reports != filings.end()) {
                const auto& versions = reports->second;
                const auto available = std::find_if(versions.rbegin(), versions.rend(), [&](const Snapshot& report) {
                    return report.filed < date && daysBetween(report.periodEnd, date) <= 550;
                });
                if (available != versions.rend()) {
                    known.emplace(symbol, &*available);
                }
            }
        }
        std::vector<std::pair<int, std::string>> ranked;
        std::vector<std::pair<double, std::string>> valued;
        std::vector<double> monthYields;
        for (const auto& entry : known) {
            if (const auto value = yields.find({date, entry.first}); value != yields.end()) {
                monthYields.push_back(value->second);
            }
        }
        for (const auto& [symbol, report] : known) {
            int doubledRank = 0;
            for (const auto& [peer, peerReport] : known) {
                if (peer == symbol) {
                    continue;
                }
                for (std::size_t i = 0; i < report->factors.size(); ++i) {
                    doubledRank += 2 * (peerReport->factors[i] < report->factors[i]) +
                        (peerReport->factors[i] == report->factors[i]);
                }
            }
            ranked.emplace_back(-doubledRank, symbol);
            double valuationRank = 0.5;
            if (const auto value = yields.find({date, symbol});
                value != yields.end() && monthYields.size() > 1) {
                const auto lower = std::count_if(monthYields.begin(), monthYields.end(),
                    [&](double peer) { return peer < value->second; });
                const auto ties = std::count(monthYields.begin(), monthYields.end(), value->second);
                valuationRank = (lower + (ties - 1) / 2.0) / (monthYields.size() - 1);
            }
            const double fundamentalRanks = known.size() > 1 ?
                doubledRank / (2.0 * (known.size() - 1)) : 2.0;
            const double total = std::round((fundamentalRanks + valuationRank) * 1e12) / 1e12;
            valued.emplace_back(-total, symbol);
        }
        std::sort(ranked.begin(), ranked.end());
        std::sort(valued.begin(), valued.end());
        for (const auto& entry : valued) {
            const auto& symbol = entry.second;
            if (inTrend.count(symbol) && picks[7].size() < 5) {
                picks[7].push_back(symbol);
                if (picks[6].size() < 3) {
                    picks[6].push_back(symbol);
                }
            }
        }
        for (const auto& entry : ranked) {
            const auto& symbol = entry.second;
            if (picks[2].size() < 5) {
                picks[2].push_back(symbol);
            }
            if (inTrend.count(symbol) && picks[1].size() < 5) {
                picks[1].push_back(symbol);
                if (picks[0].size() < 3) {
                    picks[0].push_back(symbol);
                }
            }
        }
    }
    return rebalances;
}

struct Portfolio {
    std::map<std::string, double> shares;
    double cash = capital;
    double peak = capital;
    double drawdown = 0;
    double ending = capital;
    int orders = 0;

    void rebalance(const std::vector<std::string>& selected, const Prices& prices, const std::string& date) {
        const std::set<std::string> desired(selected.begin(), selected.end());
        std::map<std::string, double> before;
        double wealth = cash;
        for (const auto& [symbol, quantity] : shares) {
            const double value = quantity * prices.at(symbol).at(date).open;
            before.emplace(symbol, value);
            wealth += value;
        }
        for (const auto& symbol : desired) {
            before.try_emplace(symbol, 0);
        }
        double budget = wealth;
        for (int attempt = 0; attempt < 20; ++attempt) {
            const double allocation = desired.empty() ? 0 : budget / desired.size();
            int count = 0;
            for (const auto& [symbol, value] : before) {
                count += std::abs((desired.count(symbol) ? allocation : 0) - value) > 1e-7;
            }
            const double afterFees = wealth - count * commission;
            if (afterFees < 0) {
                throw std::runtime_error("Portfolio cannot cover rebalance commissions");
            }
            if (std::abs(afterFees - budget) < 1e-8) {
                shares.clear();
                for (const auto& symbol : desired) {
                    shares.emplace(symbol, allocation / prices.at(symbol).at(date).open);
                }
                cash = afterFees - allocation * desired.size();
                orders += count;
                return;
            }
            budget = afterFees;
        }
        throw std::runtime_error("Commission calculation did not converge");
    }

    void mark(const Prices& prices, const std::string& date, bool liquidate) {
        ending = cash;
        for (const auto& [symbol, quantity] : shares) {
            ending += quantity * prices.at(symbol).at(date).close;
        }
        if (liquidate) {
            orders += static_cast<int>(shares.size());
            ending -= commission * shares.size();
        }
        peak = std::max(peak, ending);
        drawdown = std::min(drawdown, ending / peak - 1);
    }
};
}

int runPortfolioReplay(const char* pricePath, const char* filingPath, const char* from, const char* through, const char* yieldPath) {
    try {
        if (daysBetween(from, through) < 0) {
            throw std::runtime_error("End date precedes start date");
        }
        Prices prices;
        Filings filings;
        readRows(pricePath, "symbol,date,open,close", [&](const auto& fields) {
            if (fields.size() != 4 || fields[0].empty()) {
                throw std::runtime_error("Expected symbol, date, open and close");
            }
            daysBetween(fields[1], fields[1]);
            const Price price{parseNumber(fields[2], 0), parseNumber(fields[3], 0)};
            if (price.open <= 0 || price.close <= 0 ||
                !prices[fields[0]].emplace(fields[1], price).second) {
                throw std::runtime_error("Invalid or duplicate price");
            }
        });
        readRows(filingPath, "symbol,period_end,filed,accession,revenue_growth,operating_margin,fcf_margin,lower_dilution",
            [&](const auto& fields) {
                if (fields.size() != 8 || fields[0].empty() || fields[3].empty() ||
                    daysBetween(fields[1], fields[2]) < 0) {
                    throw std::runtime_error("Invalid filing metadata");
                }
                Snapshot report{fields[1], fields[2], fields[3], {}};
                for (std::size_t i = 0; i < report.factors.size(); ++i) {
                    report.factors[i] = parseNumber(fields[i+4], -std::numeric_limits<double>::infinity());
                }
                filings[fields[0]].push_back(report);
            });
        for (auto& [symbol, reports] : filings) {
            const auto key = [](const Snapshot& report) {
                return std::tie(report.periodEnd, report.filed, report.accession);
            };
            std::sort(reports.begin(), reports.end(), [&](const Snapshot& a, const Snapshot& b) { return key(a) < key(b); });
            if (std::adjacent_find(reports.begin(), reports.end(), [&](const Snapshot& a, const Snapshot& b) {
                return key(a) == key(b);
            }) != reports.end()) {
                throw std::runtime_error("Duplicate filing snapshot for " + symbol);
            }
        }
        Yields yields;
        if (yieldPath) {
            readRows(yieldPath, "symbol,rebalance_date,fcf_yield", [&](const auto& fields) {
                if (fields.size() != 3 || !prices.count(fields[0]) ||
                    !prices.at(fields[0]).count(fields[1])) {
                    throw std::runtime_error("Expected a symbol and date present in the price file");
                }
                const auto value = parseNumber(fields[2], -std::numeric_limits<double>::infinity());
                if (!yields.emplace(std::make_pair(fields[1], fields[0]), value).second) {
                    throw std::runtime_error("Duplicate valuation input");
                }
            });
            if (yields.empty()) {
                throw std::runtime_error("No free cash flow yield rows");
            }
        }
        const auto rebalances = select(prices, filings, from, through, yields);
        if (rebalances.empty()) {
            throw std::runtime_error("No monthly rebalance dates");
        }
        constexpr std::array<const char*, 8> names{"Fundamentals + trend top 3", "Fundamentals + trend top 5",
            "Fundamentals top 5", "Trend-filtered watchlist", "Equal-weight watchlist", "SPY", "Fundamentals + yield + trend top 3", "Fundamentals + yield + trend top 5"};
        std::array<Portfolio, names.size()> portfolios;
        const std::size_t count = yieldPath ? names.size() : 6;
        const auto& calendar = prices.at("SPY");
        const auto end = calendar.upper_bound(through);
        for (auto day = calendar.find(rebalances.begin()->first); day != end; ++day) {
            const auto rebal = rebalances.find(day->first);
            for (std::size_t i = 0; i < count; ++i) {
                auto& portfolio = portfolios[i];
                if (rebal != rebalances.end() && (i != 5 || portfolio.shares.empty())) {
                    portfolio.rebalance(rebal->second[i], prices, day->first);
                }
                portfolio.mark(prices, day->first, std::next(day) == end);
            }
        }
        std::cout << "strategy,ending_usd,net_return_pct,max_drawdown_pct,orders,commissions_usd\n"
                  << std::fixed << std::setprecision(6);
        for (std::size_t i = 0; i < count; ++i) {
            const auto& p = portfolios[i];
            std::cout << names[i] << ',' << p.ending << ',' << 100 * (p.ending / capital - 1)
                      << ',' << 100 * p.drawdown << ',' << p.orders << ',' << p.orders * commission << '\n';
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Portfolio replay: " << error.what() << '\n';
        return 2;
    }
}
