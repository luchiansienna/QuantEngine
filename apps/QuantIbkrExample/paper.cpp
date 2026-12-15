#include "StdAfx.h"
#include "strategies.h"

#include "CommissionAndFeesReport.h"
#include "Contract.h"
#include "DefaultEWrapper.h"
#include "EClientSocket.h"
#include "EReader.h"
#include "Execution.h"
#include "Order.h"
#include "OrderCancel.h"

#include <array>
#include <chrono>
#include <iomanip>

int processClientId();

namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr int marketRequest = 1;

struct Book {
    const char* name;
    double quantity = 0;
    double cash = 0;
    int target = 0;
    int pending = 0;
    Clock::time_point nextOrder{};
};

struct WorkingOrder {
    Book* book;
    double expectedFills = 0;
    double seenFills = 0;
    bool done = false;
    bool cancelSent = false;
};

struct Fee {
    double amount;
    std::string currency;
};

class PaperRun final : public DefaultEWrapper {
public:
    PaperRun(const std::string& account, bool checkOnly, const std::string& symbol) : account_(account), checkOnly_(checkOnly) {
        contract_.symbol = symbol;
        contract_.secType = "STK";
        contract_.currency = "USD";
        contract_.exchange = "SMART";
        contract_.primaryExchange = symbol == "AAPL" ? "NASDAQ" : "ARCA";
    }

    int run() {
        if (!client_.eConnect("127.0.0.1", 7497, clientId_, false)) {
            return 1;
        }
        EReader reader(&client_, &signal_);
        reader.start();
        const auto startupLimit = Clock::now() + 45s;
        auto finishLimit = (Clock::time_point::max)();
        bool verified = false;

        while (client_.isConnected()) {
            signal_.waitForSignal();
            reader.processMsgs();
            const auto now = Clock::now();
            if (checkOnly_ && pricesRequested_ && !stop_) {
                client_.eDisconnect();
                std::cout << "Paper preflight passed. " << contract_.symbol << " is flat and has no open orders.\n";
                return 0;
            }
            if (!started_ && (stop_ || now >= startupLimit)) {
                break;
            }
            if (started_ && finishLimit == (Clock::time_point::max)() &&
                (stop_ || now >= cutoff_)) {
                finishLimit = now + 60s;
                stop_ = true;
            }
            if (started_) {
                manageOrders(now);
            }
            if (stop_ && flat() && accountQuantity_ == 0 && commissionsReady()) {
                verified = true;
                break;
            }
            if (now >= finishLimit) {
                break;
            }
        }
        client_.eDisconnect();
        summary(verified);
        return verified ? 0 : 1;
    }

    void managedAccounts(const std::string& accounts) override {
        if (accounts == account_ || accounts == account_ + ",") {
            accountVerified_ = true;
            requestPreflight();
        } else {
            abort("TWS did not report the expected single paper account.");
        }
    }

    void nextValidId(int id) override {
        nextId_ = id;
        requestPreflight();
    }

    void position(const std::string& account, const Contract& contract, Decimal amount, double) override {
        if (account == account_ && contract.symbol == contract_.symbol && contract.secType == "STK") {
            accountQuantity_ = DecimalFunctions::decimalToDouble(amount);
        }
    }

    void positionEnd() override {
        positionsReady_ = true;
        requestPrices();
    }

    void openOrder(int id, const Contract& contract, const Order&, const OrderState&) override {
        if (contract.symbol == contract_.symbol && !orders_.count(id)) {
            abort("Found an unrelated order for the test symbol. Paper test stopped.");
        }
    }

    void openOrderEnd() override {
        ordersReady_ = true;
        requestPrices();
    }

    void tickPrice(int request, TickType field, double price, const TickAttrib&) override {
        if (request != marketRequest || (field != LAST && field != DELAYED_LAST) || stop_) {
            return;
        }
        const auto signals = strategies_.update(price);
        if (!signals) {
            return;
        }
        if (!started_) {
            started_ = true;
            cutoff_ = Clock::now() + 60s;
            std::cout << contract_.symbol << " paper test started. One-share position limit per strategy.\n" << std::flush;
        }
        books_[0].target = signals->momentum;
        books_[1].target = signals->meanReversion;
    }

    void orderStatus(int id, const std::string& status, Decimal filled, Decimal,
                     double, long long, int, double, int, const std::string&, double) override {
        const auto it = orders_.find(id);
        if (it == orders_.end()) {
            return;
        }
        auto& order = it->second;
        if (status == "Filled" || status == "Cancelled" || status == "ApiCancelled") {
            order.expectedFills = DecimalFunctions::decimalToDouble(filled);
            order.done = true;
        }
        if (status == "Inactive") {
            abort("TWS marked a test order inactive. Check TWS for pending orders.");
        }
    }

    void execDetails(int, const Contract&, const Execution& fill) override {
        const auto it = orders_.find(fill.orderId);
        if (it == orders_.end() || fill.acctNumber != account_ || fill.clientId != clientId_) {
            return;
        }
        if (!fills_.emplace(fill.execId, it->second.book).second) {
            return;
        }
        auto& order = it->second;
        const double shares = DecimalFunctions::decimalToDouble(fill.shares);
        const double signedShares = fill.side == "BOT" ? shares : -shares;
        order.seenFills += shares;
        order.book->quantity += signedShares;
        order.book->cash -= signedShares * fill.price;
        std::cout << order.book->name << " fill " << fill.execId << ' '
                  << fill.side << ' ' << shares << " @ " << fill.price << '\n' << std::flush;
    }

    void commissionAndFeesReport(const CommissionAndFeesReport& report) override {
        fees_[report.execId] = {report.commissionAndFees, report.currency};
    }

    void error(int id, time_t, int code, const std::string& message, const std::string&) override {
        std::cerr << "IBKR " << code << " (" << id << ") " << message << '\n';
        if (code == 321 || code == 326 || code == 1100 || code == 1300 ||
            (id == marketRequest && (code == 200 || code == 354 || code == 10186)) ||
            (orders_.count(id) && (code == 201 || code == 202 || code == 10147 || code == 10148))) {
            abort("Broker reported a test error. Stopping new entries.");
        }
    }

private:
    void abort(const char* reason) {
        stop_ = true;
        failed_ = true;
        std::cerr << reason << '\n';
    }

    void requestPreflight() {
        if (nextId_ > 0 && accountVerified_ && !preflight_ && !stop_) {
            preflight_ = true;
            client_.reqPositions();
            client_.reqAllOpenOrders();
        }
    }

    void requestPrices() {
        if (!positionsReady_ || !ordersReady_ || pricesRequested_ || stop_) {
            return;
        }
        if (accountQuantity_ != 0) {
            abort("The paper account already has a position for the test symbol.");
            return;
        }
        pricesRequested_ = true;
        if (checkOnly_) {
            return;
        }
        client_.reqMarketDataType(3);
        client_.reqMktData(marketRequest, contract_, "", false, false, {});
    }

    void manageOrders(Clock::time_point now) {
        for (auto& book : books_) {
            if (book.pending) {
                auto& order = orders_.at(book.pending);
                if (order.done && order.seenFills == order.expectedFills) {
                    book.pending = 0;
                } else {
                    if (stop_ && !order.done && !order.cancelSent && !orderIsExit(book.pending)) {
                        order.cancelSent = true;
                        client_.cancelOrder(book.pending, OrderCancel{});
                    }
                    continue;
                }
            }
            if (!stop_ && (now < book.nextOrder || now + 2s >= cutoff_)) {
                continue;
            }
            const double delta = (stop_ ? 0 : book.target) - book.quantity;
            if (delta == 0 || (stop_ && exitSent_[&book == &books_[1]])) {
                continue;
            }
            Order order;
            order.account = account_;
            order.action = delta > 0 ? "BUY" : "SELL";
            order.totalQuantity = DecimalFunctions::doubleToDecimal(std::abs(delta));
            order.orderType = "MKT";
            order.tif = "DAY";
            order.orderRef = book.name;
            order.transmit = true;
            book.pending = nextId_++;
            book.nextOrder = now + 2s;
            orders_.emplace(book.pending, WorkingOrder{&book});
            if (stop_) {
                exitSent_[&book == &books_[1]] = book.pending;
            }
            std::cout << book.name << " order " << book.pending << ' ' << order.action << ' '
                      << std::abs(delta) << (stop_ ? " close" : "") << '\n' << std::flush;
            client_.placeOrder(book.pending, contract_, order);
        }
    }

    bool orderIsExit(int id) const {
        return id == exitSent_[0] || id == exitSent_[1];
    }

    bool flat() const {
        return std::all_of(books_.begin(), books_.end(), [](const Book& book) {
            return book.quantity == 0 && book.pending == 0;
        });
    }

    bool commissionsReady() const {
        return std::all_of(fills_.begin(), fills_.end(), [&](const auto& fill) {
            const auto fee = fees_.find(fill.first);
            return fee != fees_.end() && fee->second.currency == "USD" &&
                std::isfinite(fee->second.amount) && std::abs(fee->second.amount) < 10000;
        });
    }

    void summary(bool verified) const {
        std::cout << std::fixed << std::setprecision(2);
        for (const auto& book : books_) {
            double fees = 0;
            int fillCount = 0;
            for (const auto& fill : fills_) {
                if (fill.second == &book) {
                    ++fillCount;
                    const auto fee = fees_.find(fill.first);
                    if (fee != fees_.end() && fee->second.currency == "USD") {
                        fees += fee->second.amount;
                    }
                }
            }
            std::cout << book.name << " fills=" << fillCount << " position=" << book.quantity;
            if (verified) {
                std::cout << " gross USD=" << book.cash << " fees USD=" << fees
                          << " net USD=" << book.cash - fees;
            }
            std::cout << '\n';
        }
        if (!verified) {
            std::cerr << "No verified final P&L. Check TWS for outstanding test orders and positions.\n";
        } else if (failed_) {
            std::cerr << "The run ended early after a broker error.\n";
        }
    }

    const std::string account_;
    const bool checkOnly_;
    const int clientId_ = processClientId();
    Contract contract_;
    EReaderOSSignal signal_{250};
    EClientSocket client_{this, &signal_};
    Strategies strategies_;
    std::array<Book, 2> books_{{{"momentum"}, {"mean-reversion"}}};
    std::array<int, 2> exitSent_{};
    std::map<int, WorkingOrder> orders_;
    std::map<std::string, Book*> fills_;
    std::map<std::string, Fee> fees_;
    Clock::time_point cutoff_{};
    int nextId_ = 0;
    double accountQuantity_ = 0;
    bool accountVerified_ = false;
    bool positionsReady_ = false;
    bool ordersReady_ = false;
    bool preflight_ = false;
    bool pricesRequested_ = false;
    bool started_ = false;
    bool stop_ = false;
    bool failed_ = false;
};
}

int runPaper(const std::string& account, bool checkOnly, const std::string& symbol) {
    const auto digit = account.find_first_of("0123456789");
    if ((digit != 2 && digit != 3) || account.substr(0, 2) != "DU" ||
        (digit == 3 && account[2] != 'R') ||
        account.find_first_not_of("0123456789", digit) != std::string::npos) {
        std::cerr << "Provide the paper account ID displayed in TWS. Expected DU or DUR followed by digits.\n";
        return 2;
    }
    return PaperRun(account, checkOnly, symbol).run();
}
