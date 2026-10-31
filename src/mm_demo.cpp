#include "adaptive_market_maker.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <random>
#include <string>

static Timestamp at_us(uint64_t us) {
    return Timestamp(std::chrono::duration_cast<Timestamp::duration>(
        std::chrono::microseconds(us)));
}

struct DemoSignals : ISignalSource {
    EngineSignalSource engine;
    double buy_spoof = 0.0;
    double sell_spoof = 0.0;

    explicit DemoSignals(const OrderBook* book) : engine(book) {}

    LiquidityView liquidity() const override { return engine.liquidity(); }
    double spoofing_score(OrderSide side) const override {
        return side == OrderSide::BUY ? buy_spoof : sell_spoof;
    }
};

int main() {
    std::cout << "=== Adaptive Market Maker simulation ===\n";
    std::cout << "Synthetic mid walk, external anchors, Poisson-style market orders.\n\n";

    OrderBook book("MM-DEMO", 0.01);
    book.add_limit_order(OrderSide::BUY, 98.00, 10000, 1);
    book.add_limit_order(OrderSide::SELL, 102.00, 10000, 2);

    MarketMakerConfig cfg;
    cfg.participant_id = 7;
    cfg.gamma = 0.15;
    cfg.k = 50.0;
    cfg.horizon = 1.0;
    cfg.tick_size = 0.01;
    cfg.base_size = 10;
    cfg.max_quote_size = 10;
    cfg.max_inventory = 50;
    cfg.max_notional = 1'000'000.0;
    cfg.max_loss = 1e9;
    cfg.max_drawdown = 0.0;
    cfg.thin_depth_threshold = 50.0;
    cfg.min_spread_ticks = 1.0;
    cfg.max_spread_ticks = 20.0;
    cfg.requote_interval_us = 300000;
    cfg.requote_threshold_ticks = 1.0;
    cfg.spoof_threshold = 60.0;
    cfg.spoof_response = SpoofResponse::PAUSE;
    cfg.spoof_cooldown_us = 3000000;
    cfg.vol_window = 128;

    std::string err;
    if (!cfg.valid(&err)) {
        std::cerr << "invalid config: " << err << "\n";
        return 1;
    }

    DemoSignals signals(&book);
    AdaptiveMarketMaker mm(book, cfg, signals);

    std::mt19937_64 rng(20261030);
    std::normal_distribution<double> shock(0.0, 0.02);
    std::uniform_int_distribution<int> side_pick(0, 1);
    std::uniform_int_distribution<int> size_pick(1, 8);

    double mid = 100.00;
    int64_t peak_abs_inventory = 0;
    uint64_t market_orders = 0;

    constexpr int kSteps = 600;
    for (int i = 0; i < kSteps; ++i) {
        mid += shock(rng);
        mid = std::max(99.20, std::min(100.80, mid));
        mid = std::round(mid / 0.01) * 0.01;

        book.modify_order(1, 10000, mid - 2.00);
        book.modify_order(2, 10000, mid + 2.00);

        if (i >= 300 && i < 330) {
            signals.buy_spoof = 85.0;
        } else {
            signals.buy_spoof = 0.0;
        }
        signals.sell_spoof = 0.0;

        L2Snapshot snap;
        snap.best_bid = mid - 2.00;
        snap.best_ask = mid + 2.00;
        snap.mid_price = mid;

        const uint64_t now = static_cast<uint64_t>(i + 1) * 100000;
        mm.on_snapshot(snap, at_us(now));
        mm.on_timer(at_us(now));

        const OrderSide side = side_pick(rng) == 0 ? OrderSide::BUY : OrderSide::SELL;
        const Quantity qty = static_cast<Quantity>(size_pick(rng));
        const ExecutionReport rep = book.add_market_order(side, qty);
        ++market_orders;
        for (const Fill& f : rep.fills) mm.on_fill(f);

        peak_abs_inventory = std::max(peak_abs_inventory, std::abs(mm.inventory()));
    }

    mm.on_timer(at_us(static_cast<uint64_t>(kSteps + 1) * 100000));

    std::cout << "steps             : " << kSteps << "\n";
    std::cout << "market orders     : " << market_orders << "\n";
    std::cout << "peak |inventory|  : " << peak_abs_inventory << "\n";
    std::cout << "final mid         : " << std::fixed << std::setprecision(2)
              << mm.stats().mid << std::defaultfloat << "\n";
    std::cout << "book valid        : " << (book.validate(&err) ? "yes" : "no") << "\n\n";

    std::cout << "--- injected decisions ---\n";
    if (mm.decisions().empty()) {
        std::cout << "  none\n";
    } else {
        for (const auto& d : mm.decisions()) {
            std::cout << "  t=" << std::setw(8) << d.ts_us
                      << " " << (d.side == OrderSide::BUY ? "BUY " : "SELL")
                      << " " << std::setw(12) << std::left << d.action << std::right
                      << " score=" << std::setw(5) << std::fixed << std::setprecision(1)
                      << d.score << std::defaultfloat
                      << "  " << d.detail << "\n";
        }
    }

    std::cout << "\n";
    std::cout << mm.report();

    std::cout << "\n--- inventory samples (last 8) ---\n";
    const auto& history = mm.inventory_history();
    const size_t start = history.size() > 8 ? history.size() - 8 : 0;
    for (size_t i = start; i < history.size(); ++i) {
        std::cout << "  t=" << std::setw(8) << history[i].ts_us
                  << " inv=" << std::setw(4) << history[i].inventory
                  << " equity=" << std::fixed << std::setprecision(2)
                  << history[i].equity << std::defaultfloat << "\n";
    }

    std::cout << "\n--- final book ---\n";
    book.depth(3).print();
    return 0;
}
