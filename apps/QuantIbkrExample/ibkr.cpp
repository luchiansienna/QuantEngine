#include "StdAfx.h"
#include "strategies.h"

#include "Contract.h"
#include "DefaultEWrapper.h"
#include "EClientSocket.h"
#include "EReader.h"

#include <chrono>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

int processClientId() {
#ifdef _WIN32
    return static_cast<int>(GetCurrentProcessId());
#else
    return static_cast<int>(getpid());
#endif
}

namespace {
constexpr int marketDataRequest = 1;
class MarketData final : public DefaultEWrapper {
public:
    explicit MarketData(std::string symbol) {
        contract_.symbol = symbol;
        contract_.secType = "STK";
        contract_.currency = "USD";
        contract_.exchange = "SMART";
    }

    int run(int port) {
        if (!client_.eConnect("127.0.0.1", port, processClientId(), false)) {
            std::cerr << "Could not connect to the local IBKR API on port " << port << ".\n";
            return 1;
        }
        EReader reader(&client_, &signal_);
        reader.start();

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while (client_.isConnected() && !failed_ && std::chrono::steady_clock::now() < deadline) {
            signal_.waitForSignal();
            reader.processMsgs();
        }
        const bool completed = client_.isConnected() && !failed_ && printedSignals_;
        if (client_.isConnected() && requested_) {
            client_.cancelMktData(marketDataRequest);
        }
        client_.eDisconnect();
        if (!completed) {
            std::cerr << "The session did not complete with strategy signals. "
                         "Check API settings, contract resolution and data permissions.\n";
        }
        return completed ? 0 : 1;
    }

    void nextValidId(int) override {
        if (!requested_) {
            requested_ = true;
            client_.reqMarketDataType(3);
            client_.reqMktData(marketDataRequest, contract_, "", false, false, {});
        }
    }

    void tickPrice(int request, TickType field, double price, const TickAttrib&) override {
        if (request == marketDataRequest && (field == LAST || field == DELAYED_LAST)) {
            printedSignals_ = printSignals(strategies_, price) || printedSignals_;
        }
    }

    void error(int request, time_t, int code, const std::string& message, const std::string&) override {
        std::cerr << "IBKR " << code << " (" << request << ") " << message << '\n';
        if (code == 326 || code == 1100 || code == 1300 ||
            (request == marketDataRequest && (code == 200 || code == 354 || code == 10186))) {
            failed_ = true;
        }
    }

private:
    Contract contract_;
    EReaderOSSignal signal_{250};
    EClientSocket client_{this, &signal_};
    Strategies strategies_;
    bool requested_ = false;
    bool printedSignals_ = false;
    bool failed_ = false;
};
}

int runIbkr(const std::string& symbol, int port) {
    return MarketData(symbol).run(port);
}
