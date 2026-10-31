#include "adaptive_market_maker.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <random>
#include <string>
#include <vector>

static int failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::cerr << "FAIL: " << #cond << " @line " << __LINE__ << "\n"; \
        ++failures; \
    } \
} while (0)

static bool near(double a, double b, double eps = 1e-9) {
    return std::fabs(a - b) < eps;
}

static Timestamp at_us(uint64_t us) {
    return Timestamp(std::chrono::duration_cast<Timestamp::duration>(
        std::chrono::microseconds(us)));
}

struct MockSignals : ISignalSource {
    LiquidityView liq;
    double buy_score = 0.0;
    double sell_score = 0.0;

    MockSignals() {
        liq.depth_near_mid = 100000.0;
    }

    LiquidityView liquidity() const override { return liq; }
    double spoofing_score(OrderSide side) const override {
        return side == OrderSide::BUY ? buy_score : sell_score;
    }
};

static MarketMakerConfig config() {
    MarketMakerConfig c;
    c.tick_size = 0.01;
    c.base_size = 10;
    c.max_quote_size = 10;
    c.max_inventory = 100;
    c.max_notional = 1e9;
    c.max_loss = 1e9;
    c.max_drawdown = 0.0;
    c.thin_depth_threshold = 0.0;
    c.min_spread_ticks = 1.0;
    c.max_spread_ticks = 100.0;
    c.requote_interval_us = 1000000;
    c.requote_threshold_ticks = 1.0;
    c.spoof_threshold = 60.0;
    c.spoof_response = SpoofResponse::PAUSE;
    c.spoof_cooldown_us = 5000000;
    c.vol_window = 64;
    return c;
}

static bool has_decision(const AdaptiveMarketMaker& mm, const std::string& action) {
    for (const auto& d : mm.decisions()) {
        if (d.action == action) return true;
    }
    return false;
}

static bool on_tick(Price price, Price tick) {
    return near(price / tick, std::round(price / tick), 1e-7);
}

static void test_model_is_monotone() {
    CHECK(near(AdaptiveMarketMaker::reservation_price(100.0, 0, 0.1, 0.1, 1.0), 100.0));
    CHECK(AdaptiveMarketMaker::reservation_price(100.0, 10, 0.1, 0.1, 1.0) < 100.0);
    CHECK(AdaptiveMarketMaker::reservation_price(100.0, -10, 0.1, 0.1, 1.0) > 100.0);

    const double quiet = AdaptiveMarketMaker::optimal_spread(0.0, 0.1, 50.0, 1.0);
    const double noisy = AdaptiveMarketMaker::optimal_spread(0.5, 0.1, 50.0, 1.0);
    CHECK(quiet > 0.0);
    CHECK(noisy > quiet);
    CHECK(near(AdaptiveMarketMaker::optimal_spread(0.5, 0.0, 50.0, 1.0), 0.0));
}

static void test_config_loading_and_validation() {
    std::string err;
    const auto from_kv = MarketMakerConfig::from_key_value(
        "gamma = 0.2\n"
        "base_size = 5\n"
        "spoof_response = widen\n"
        "flatten_on_kill = false\n", &err);
    CHECK(from_kv.has_value());
    if (from_kv) {
        CHECK(near(from_kv->gamma, 0.2));
        CHECK(from_kv->base_size == 5);
        CHECK(from_kv->spoof_response == SpoofResponse::WIDEN);
        CHECK(!from_kv->flatten_on_kill);
    }

    const auto from_json = MarketMakerConfig::from_json(
        R"({"gamma":0.2,"base_size":5,"spoof_response":"reduce_size","tick_size":0})",
        &err);
    CHECK(from_json.has_value());
    if (from_json) {
        CHECK(near(from_json->gamma, 0.2));
        CHECK(from_json->base_size == 5);
        CHECK(from_json->spoof_response == SpoofResponse::REDUCE_SIZE);
        CHECK(near(from_json->tick_size, 0.0));
    }

    CHECK(!MarketMakerConfig::from_key_value("gamma = 0.2\nnonsense = 1\n", &err));
    CHECK(!err.empty());
    CHECK(!MarketMakerConfig::from_json(R"({"base_size":{}})", &err));

    MarketMakerConfig invalid;
    invalid.max_loss = 0.0;
    CHECK(!invalid.valid(&err));
}

static void test_engine_signal_adapter() {
    OrderBook book("SIG", 0.01);
    book.add_limit_order(OrderSide::BUY, 99.99, 10, 1);
    book.add_limit_order(OrderSide::SELL, 100.01, 30, 2);

    EngineSignalSource source(&book);
    const LiquidityView v = source.liquidity();
    CHECK(near(v.depth_near_mid, 40.0));
    CHECK(near(v.imbalance, -0.5));
    CHECK(near(v.bid_wall, 10.0));
    CHECK(near(v.ask_wall, 30.0));
    CHECK(!v.bid_void);
    CHECK(!v.ask_void);
    CHECK(near(source.spoofing_score(OrderSide::BUY), 0.0));
}

static void test_quotes_are_on_tick_and_do_not_cross() {
    OrderBook book("MM", 0.01);
    book.add_limit_order(OrderSide::BUY, 99.90, 100, 1);
    book.add_limit_order(OrderSide::SELL, 100.10, 100, 2);

    MockSignals signals;
    MarketMakerConfig cfg = config();
    AdaptiveMarketMaker mm(book, cfg, signals);

    mm.on_timer(at_us(1000000));
    CHECK(mm.stats().has_bid);
    CHECK(mm.stats().has_ask);
    CHECK(mm.bid_price().has_value());
    CHECK(mm.ask_price().has_value());
    if (mm.bid_price() && mm.ask_price()) {
        CHECK(*mm.bid_price() < *mm.ask_price());
        CHECK(on_tick(*mm.bid_price(), 0.01));
        CHECK(on_tick(*mm.ask_price(), 0.01));
        CHECK(*mm.ask_price() - *mm.bid_price() >= 0.01 - 1e-9);
    }
    CHECK(mm.stats().quote_orders == 2);
    CHECK(mm.stats().spread >= 0.01 - 1e-9);
}

static void test_spoof_pause_and_recovery() {
    OrderBook book("SPOOF", 0.01);
    book.add_limit_order(OrderSide::BUY, 99.00, 100, 1);
    book.add_limit_order(OrderSide::SELL, 101.00, 100, 2);

    MockSignals signals;
    signals.buy_score = 90.0;

    MarketMakerConfig cfg = config();
    AdaptiveMarketMaker mm(book, cfg, signals);

    mm.on_timer(at_us(1000000));
    CHECK(!mm.stats().has_bid);
    CHECK(mm.stats().has_ask);
    CHECK(has_decision(mm, "pause"));

    signals.buy_score = 0.0;
    mm.on_timer(at_us(2000000));
    CHECK(mm.stats().has_bid);
    CHECK(mm.stats().has_ask);
    CHECK(has_decision(mm, "recover"));
}

static void test_position_limit_stops_the_bid() {
    OrderBook book("LIMIT", 0.01);
    book.add_limit_order(OrderSide::BUY, 99.00, 1000, 1);
    book.add_limit_order(OrderSide::SELL, 101.00, 1000, 2);

    MockSignals signals;
    MarketMakerConfig cfg = config();
    cfg.max_inventory = 10;
    AdaptiveMarketMaker mm(book, cfg, signals);

    mm.on_timer(at_us(1000000));
    CHECK(mm.stats().has_bid);
    const Price quoted_bid = *mm.bid_price();

    const ExecutionReport sell = book.add_market_order(OrderSide::SELL, 10);
    CHECK(sell.accepted());
    CHECK(sell.fills.size() == 1);
    for (const Fill& f : sell.fills) mm.on_fill(f);
    CHECK(mm.inventory() == 10);
    CHECK(near(mm.stats().cash, -10.0 * quoted_bid));

    mm.on_timer(at_us(2000000));
    CHECK(!mm.stats().has_bid);
    CHECK(mm.stats().has_ask);
    CHECK(mm.inventory() == cfg.max_inventory);
}

static void test_kill_switch_flattens_inventory() {
    OrderBook book("KILL", 0.01);
    book.add_limit_order(OrderSide::BUY, 99.00, 1000, 1);
    book.add_limit_order(OrderSide::SELL, 101.00, 1000, 2);

    MockSignals signals;
    MarketMakerConfig cfg = config();
    cfg.max_inventory = 20;
    cfg.base_size = 10;
    cfg.max_quote_size = 10;
    cfg.max_loss = 50.0;
    cfg.flatten_on_kill = true;
    AdaptiveMarketMaker mm(book, cfg, signals);

    mm.on_timer(at_us(1000000));
    const ExecutionReport sell = book.add_market_order(OrderSide::SELL, 10);
    for (const Fill& f : sell.fills) mm.on_fill(f);
    CHECK(mm.inventory() == 10);
    CHECK(!mm.killed());

    L2Snapshot crash;
    crash.best_bid = 90.00;
    crash.best_ask = 90.02;
    crash.mid_price = 90.01;
    mm.on_snapshot(crash, at_us(2000000));

    CHECK(mm.killed());
    CHECK(mm.inventory() == 0);
    CHECK(!mm.bid_price().has_value());
    CHECK(!mm.ask_price().has_value());
    CHECK(mm.stats().killed);
    CHECK(has_decision(mm, "kill"));
}

struct SimulationResult {
    MMStats stats;
    int64_t min_inventory = 0;
    int64_t max_inventory = 0;
    bool reconciled = false;
};

static SimulationResult simulate(uint64_t seed, int steps) {
    OrderBook book("SIM", 0.01);
    book.add_limit_order(OrderSide::BUY, 98.00, 10000, 1);
    book.add_limit_order(OrderSide::SELL, 102.00, 10000, 2);

    MockSignals signals;
    MarketMakerConfig cfg = config();
    cfg.max_inventory = 50;
    cfg.base_size = 5;
    cfg.max_quote_size = 5;
    cfg.max_loss = 1e9;
    cfg.max_drawdown = 0.0;
    cfg.max_notional = 1e9;
    cfg.requote_interval_us = 200000;
    cfg.requote_threshold_ticks = 1.0;
    cfg.vol_window = 64;
    cfg.tick_size = 0.01;

    AdaptiveMarketMaker mm(book, cfg, signals);

    std::mt19937_64 rng(seed);
    std::normal_distribution<double> shock(0.0, 0.02);
    std::uniform_int_distribution<int> side_pick(0, 1);
    std::uniform_int_distribution<int> size_pick(1, 5);

    double mid = 100.00;
    int64_t min_inventory = 0;
    int64_t max_inventory = 0;

    for (int i = 0; i < steps; ++i) {
        mid += shock(rng);
        mid = std::max(99.20, std::min(100.80, mid));
        mid = std::round(mid / 0.01) * 0.01;

        book.modify_order(1, 10000, mid - 2.00);
        book.modify_order(2, 10000, mid + 2.00);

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
        for (const Fill& f : rep.fills) mm.on_fill(f);

        min_inventory = std::min(min_inventory, mm.inventory());
        max_inventory = std::max(max_inventory, mm.inventory());
    }

    const uint64_t end = static_cast<uint64_t>(steps + 1) * 100000;
    mm.on_timer(at_us(end));

    SimulationResult r;
    r.stats = mm.stats();
    r.min_inventory = min_inventory;
    r.max_inventory = max_inventory;

    const double marked = r.stats.cash + static_cast<double>(r.stats.inventory) * r.stats.mid;
    const double decomposed = r.stats.realized_pnl + r.stats.unrealized_pnl;
    r.reconciled = near(r.stats.equity, marked, 1e-6) &&
                   near(r.stats.equity, decomposed, 1e-6) &&
                   near(r.stats.inventory_pnl,
                        r.stats.equity - r.stats.spread_capture_pnl, 1e-6);
    return r;
}

static void test_simulation_invariants_and_determinism() {
    const SimulationResult a = simulate(20261030, 300);
    const SimulationResult b = simulate(20261030, 300);

    CHECK(a.reconciled);
    CHECK(a.stats.fill_count > 0);
    CHECK(a.stats.quote_orders > 0);
    CHECK(a.stats.fill_rate >= 0.0 && a.stats.fill_rate <= 1.0 + 1e-9);
    CHECK(a.stats.quote_uptime >= 0.0 && a.stats.quote_uptime <= 1.0 + 1e-9);
    CHECK(a.min_inventory >= -50);
    CHECK(a.max_inventory <= 50);
    CHECK(!a.stats.killed);

    CHECK(near(a.stats.equity, b.stats.equity, 1e-9));
    CHECK(near(a.stats.cash, b.stats.cash, 1e-9));
    CHECK(a.stats.inventory == b.stats.inventory);
    CHECK(a.stats.fill_count == b.stats.fill_count);
    CHECK(a.stats.filled_qty == b.stats.filled_qty);
    CHECK(a.stats.quote_orders == b.stats.quote_orders);
}

int main() {
    test_model_is_monotone();
    test_config_loading_and_validation();
    test_engine_signal_adapter();
    test_quotes_are_on_tick_and_do_not_cross();
    test_spoof_pause_and_recovery();
    test_position_limit_stops_the_bid();
    test_kill_switch_flattens_inventory();
    test_simulation_invariants_and_determinism();

    if (failures == 0) std::cout << "All tests passed\n";
    else               std::cout << failures << " test(s) FAILED\n";
    return failures == 0 ? 0 : 1;
}
