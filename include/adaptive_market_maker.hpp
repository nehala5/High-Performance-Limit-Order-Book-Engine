#pragma once

#include "event.h"
#include "execution.h"
#include "market_data.h"
#include "order_book.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The liquidity map is a separate analytics concern. This module only needs the
// handful of numbers it can act on: how deep the book is near the mid, whether
// one side is crowded, and whether there is a hole where a quote would sit.
struct LiquidityView {
    double depth_near_mid = 0.0;
    // (bid depth - ask depth) / (bid depth + ask depth), in [-1, 1].
    double imbalance = 0.0;
    // Largest single level on each side, for reporting and wall detection.
    double bid_wall = 0.0;
    double ask_wall = 0.0;
    // A void is a price gap big enough that a quote inside it would be exposed.
    bool bid_void = false;
    bool ask_void = false;
};

// Injected so the market maker never depends on the concrete microstructure or
// spoofing modules. Tests supply a mock; production supplies EngineSignalSource.
class ISignalSource {
public:
    virtual ~ISignalSource() = default;

    virtual LiquidityView liquidity() const = 0;

    // A spoofing score in [0, 100] for one side of the book. The detector's own
    // alert scale is 0..100; keeping the same units here avoids a silent
    // rescaling at the boundary.
    virtual double spoofing_score(OrderSide side) const = 0;
};

class MicrostructureAnalyzer;
class SpoofDetector;

// Adapter over the two analytics modules already in the engine. It is optional:
// the market maker works with any ISignalSource, including a test mock.
class EngineSignalSource : public ISignalSource {
public:
    EngineSignalSource() = default;
    explicit EngineSignalSource(const OrderBook* book) : book_(book) {}

    void set_book(const OrderBook* book) { book_ = book; }
    void set_microstructure(const MicrostructureAnalyzer* micro) { micro_ = micro; }
    void set_detector(const SpoofDetector* detector) { detector_ = detector; }

    LiquidityView liquidity() const override;
    double spoofing_score(OrderSide side) const override;

private:
    const OrderBook*          book_ = nullptr;
    const MicrostructureAnalyzer* micro_ = nullptr;
    const SpoofDetector*      detector_ = nullptr;
};

enum class SpoofResponse : uint8_t {
    WIDEN = 0,
    REDUCE_SIZE = 1,
    PAUSE = 2,
};

struct MarketMakerConfig {
    // Avellaneda-Stoikov parameters. `horizon` is in the same time unit as the
    // volatility estimate; in simulation it is a fixed rolling horizon.
    double   gamma = 0.10;
    double   k = 50.0;
    double   horizon = 1.0;

    // Volatility: EWMA of squared log returns. `vol_window` bounds the retained
    // return history; 0 keeps all of it. `vol_decay` is the EWMA lambda.
    double   vol_decay = 0.94;
    size_t   vol_window = 512;

    Price    tick_size = 0.01;       // 0 = take the engine's tick size
    Quantity base_size = 10;
    Quantity max_quote_size = 20;

    int64_t  max_inventory = 100;    // hard position limit, in units
    double   max_notional = 100000.0;
    double   max_loss = 1000.0;      // negative equity that trips the kill switch
    double   max_drawdown = 1000.0;  // peak-to-trough equity drawdown; 0 disables

    // Adaptive widening and sizing.
    double   imbalance_widen_threshold = 0.60;
    double   thin_depth_threshold = 50.0;
    double   widening_factor = 2.0;
    double   thin_liquidity_size_factor = 0.5;
    double   inventory_size_floor = 0.10;   // minimum fraction of base size
    double   min_spread_ticks = 1.0;
    double   max_spread_ticks = 100.0;

    // Manipulation response.
    double   spoof_threshold = 60.0;
    SpoofResponse spoof_response = SpoofResponse::PAUSE;
    double   spoof_widen_factor = 2.0;
    double   spoof_size_factor = 0.5;
    uint64_t spoof_cooldown_us = 5000000;   // 5 seconds

    // Quote refresh. Requote when the mid has moved at least this many ticks,
    // or when the timer has expired, whichever comes first.
    double   requote_threshold_ticks = 1.0;
    uint64_t requote_interval_us = 1000000;

    // Fat-finger sanity: never quote further than this fraction from the mid.
    double   max_distance_from_mid_pct = 0.05;

    // Identity used in logs and reports. The engine has no participant field on
    // Order, so this is carried by the module's own quote records.
    uint64_t participant_id = 0;

    // On a kill, cancel and (when possible) flatten with a market order.
    bool     flatten_on_kill = true;

    bool valid(std::string* err = nullptr) const;

    // Loading helpers. Both reject malformed values and return nullopt with a
    // human-readable reason rather than silently clamping.
    static std::optional<MarketMakerConfig> from_json(const std::string& text,
                                                       std::string* err = nullptr);
    static std::optional<MarketMakerConfig> from_key_value(const std::string& text,
                                                           std::string* err = nullptr);
    static std::optional<MarketMakerConfig> load(const std::string& path,
                                                  std::string* err = nullptr);
};

struct MMDecision {
    uint64_t    ts_us = 0;
    OrderSide   side = OrderSide::BUY;
    std::string action;        // "widen", "reduce_size", "pause", "recover", "kill"
    double      score = 0.0;
    std::string detail;
};

struct InventorySample {
    uint64_t ts_us = 0;
    int64_t  inventory = 0;
    double   equity = 0.0;
};

struct MMStats {
    uint64_t participant_id = 0;
    uint64_t now_us = 0;

    bool     killed = false;
    bool     has_bid = false;
    bool     has_ask = false;
    Price    bid = 0.0;
    Price    ask = 0.0;
    Price    mid = 0.0;
    double   sigma = 0.0;
    double   spread = 0.0;

    int64_t  inventory = 0;
    double   cash = 0.0;
    double   realized_pnl = 0.0;
    double   unrealized_pnl = 0.0;
    double   equity = 0.0;

    // Attribution: spread capture is measured on passive fills against the mid
    // at the moment of the fill. The inventory component is the residual.
    double   spread_capture_pnl = 0.0;
    double   inventory_pnl = 0.0;

    uint64_t fill_count = 0;
    uint64_t filled_qty = 0;
    uint64_t quote_orders = 0;
    uint64_t quote_cancels = 0;
    uint64_t quote_refreshes = 0;
    uint64_t risk_blocks = 0;
    uint64_t spoof_decisions = 0;

    double   fill_rate = 0.0;
    double   avg_spread_captured = 0.0;
    double   order_to_trade_ratio = 0.0;
    double   quote_uptime = 0.0;

    double   peak_equity = 0.0;
    double   max_drawdown = 0.0;
    uint64_t inventory_samples = 0;
};

// Simulated market-making agent. It reads public book state, computes an
// Avellaneda-Stoikov quote pair, and submits both sides through the engine's
// ordinary order entry path. Every accounting decision is made here; the
// matching engine remains unaware of the agent.
//
// Delivery order matters: call on_fill() for each execution of one of the
// agent's resting orders, and on_event() for the book events that accompanied
// it. on_timer() is the only place that cancels/replaces quotes.
class AdaptiveMarketMaker {
public:
    AdaptiveMarketMaker(OrderBook& book, MarketMakerConfig cfg,
                        ISignalSource& signals);

    // Update market state from a book event. Fills are accounted separately in
    // on_fill(); lifecycle events here only keep the quote bookkeeping honest.
    void on_event(const Event& e);

    // Mark-to-market from a top-of-book / L2 snapshot when the caller already
    // has one. Optional in replay; useful when the book is not the only source
    // of truth for the mid.
    void on_snapshot(const L2Snapshot& snapshot, Timestamp now);

    // Account for one execution against one of the agent's orders.
    void on_fill(const Fill& f);

    // Risk check, refresh decision, and (if due) cancel/replace of both quotes.
    void on_timer(Timestamp now);

    // Withdraw both resting quotes without stopping the session or clearing any
    // statistics. The agent can quote again on the next on_timer().
    void cancel_quotes();

    const MMStats& stats() const { return stats_; }
    const MarketMakerConfig& config() const { return cfg_; }
    const std::vector<MMDecision>& decisions() const { return decisions_; }
    const std::vector<InventorySample>& inventory_history() const { return inventory_history_; }

    bool     killed() const { return killed_; }
    int64_t  inventory() const { return inventory_; }
    double   current_sigma() const { return sigma_; }
    Price    reservation_price() const;
    double   model_spread() const;

    std::optional<Price> bid_price() const;
    std::optional<Price> ask_price() const;

    std::string report() const;

    // Pure model pieces, exposed for tests and documentation.
    static Price reservation_price(Price mid, int64_t inventory, double sigma,
                                   double gamma, double horizon);
    static double optimal_spread(double sigma, double gamma, double k,
                                 double horizon);

private:
    struct LiveQuote {
        OrderId  id = 0;
        Price    price = 0.0;
        Quantity qty = 0;
        bool     active = false;
        uint64_t posted_us = 0;
    };

    OrderBook&        book_;
    MarketMakerConfig cfg_;
    ISignalSource&    signals_;

    Price tick_ = 0.01;

    bool  killed_ = false;

    uint64_t now_us_ = 0;
    uint64_t session_start_us_ = 0;
    uint64_t last_clock_us_ = 0;
    uint64_t quoted_us_ = 0;
    bool     clock_started_ = false;

    bool  have_mid_ = false;
    Price mid_ = 0.0;
    Price prev_mid_ = 0.0;
    bool  have_bid_ = false, have_ask_ = false;
    Price best_bid_ = 0.0, best_ask_ = 0.0;

    double sigma_ = 0.0;
    double ewma_variance_ = 0.0;
    uint64_t return_count_ = 0;
    std::vector<double> sq_returns_;
    size_t sq_return_pos_ = 0;
    bool   sq_returns_full_ = false;

    LiquidityView liq_;
    double spoof_score_[2] = {0.0, 0.0};
    bool   spoof_active_[2] = {false, false};
    uint64_t spoof_cooldown_until_us_[2] = {0, 0};

    LiveQuote bid_quote_, ask_quote_;

    // Recent own order ids, so a fill that arrives after the terminal event is
    // still recognised. Only the live quotes plus a short tail are needed.
    static constexpr size_t kOwnHistory = 64;
    std::array<OrderId, kOwnHistory> own_recent_{};
    size_t own_pos_ = 0;

    bool   have_quote_mid_ = false;
    Price  last_quote_mid_ = 0.0;
    uint64_t last_refresh_us_ = 0;

    int64_t inventory_ = 0;
    double  cash_ = 0.0;
    double  avg_cost_ = 0.0;
    double  realized_pnl_ = 0.0;
    double  spread_capture_pnl_ = 0.0;
    uint64_t fill_count_ = 0;
    uint64_t filled_qty_ = 0;
    uint64_t quote_orders_ = 0;
    uint64_t quote_cancels_ = 0;
    uint64_t quote_refreshes_ = 0;
    uint64_t posted_qty_ = 0;
    uint64_t risk_blocks_ = 0;
    double  peak_equity_ = 0.0;
    double  max_drawdown_ = 0.0;

    std::vector<MMDecision> decisions_;
    std::vector<InventorySample> inventory_history_;

    MMStats stats_;

    void advance_clock(uint64_t now_us);
    void update_market_state();
    void update_mid(Price mid);
    void refresh_signals();
    void update_spoof_state();

    void remember_own(OrderId id);
    bool is_own(OrderId id) const;
    LiveQuote* quote_for(OrderSide side);
    const LiveQuote* quote_for(OrderSide side) const;

    void cancel_quote(LiveQuote& q);
    void post_quote(OrderSide side, Price price, Quantity qty);
    Quantity desired_size(OrderSide side, Price price) const;
    bool side_paused(OrderSide side) const;

    void apply_fill(OrderSide our_side, Price price, Quantity qty, bool passive);
    void check_kill_switch();
    void trigger_kill(const std::string& reason);
    void record_decision(OrderSide side, const std::string& action,
                         double score, const std::string& detail);
    void record_inventory();

    Price mark_price() const;
    void refresh_stats();
};
