#pragma once

#include <cmath>
#include <deque>
#include <iostream>
#include <numeric>
#include <optional>

struct Signals {
    int momentum;
    int meanReversion;
    double movingAverageGapBps;
};

class Strategies {
public:
    std::optional<Signals> update(double price) {
        if (!std::isfinite(price) || price <= 0) {
            return std::nullopt;
        }
        prices_.push_back(price);
        if (prices_.size() < 5) {
            return std::nullopt;
        }

        const double slow = std::accumulate(prices_.begin(), prices_.end(), 0.0) / 5;
        const double fast = (prices_[3] + prices_[4]) / 2;
        const double deviation = price / slow - 1;
        prices_.pop_front();
        return Signals{
            (fast > slow) - (fast < slow),
            (deviation < -0.005) - (deviation > 0.005), (fast - slow) / slow * 10000
        };
    }

private:
    std::deque<double> prices_;
};

inline bool printSignals(Strategies& strategies, double price) {
    const auto signals = strategies.update(price);
    if (!signals) {
        return false;
    }
    std::cout << "price=" << price << " momentum=" << signals->momentum
              << " mean_reversion=" << signals->meanReversion << '\n';
    return true;
}
