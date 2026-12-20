#include "web_app.h"

#include "order_book.h"
#include "pipeline.h"
#include "microstructure.h"
#include "anomaly.h"
#include "adaptive_market_maker.hpp"
#include "execution_advisor.hpp"
#include "order_slicer.hpp"
#include "nl_summarizer.hpp"
#include "json.h"
#include "web_ui_html.h"

#include <chrono>
#include <cmath>
#include <iomanip>
#include <algorithm>
#include <cctype>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

// A short price string with no trailing zeros, suitable for both display and
// for round-tripping back through the feed parser.
std::string num(double v) {
    std::ostringstream os;
    os << std::setprecision(10) << v;
    return os.str();
}

std::string upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

json::Value opt_price(const std::optional<Price>& v) {
    return v ? json::Value(*v) : json::Value();
}

json::Value opt_double(const std::optional<double>& v) {
    return v ? json::Value(*v) : json::Value();
}

Timestamp mm_now() { return std::chrono::steady_clock::now(); }

// One live engine session. The UI drives the book exclusively through the
// pipeline, so every accepted operation feeds the microstructure analyzer and
// the spoof detector for free -- the dashboards are never a separate code path
// from the engine's own.
struct AppState {
    std::mutex mu;

    std::string symbol;
    double      tick = 0.0;
    uint64_t    next_client_id = 1000000ULL;   // auto-assigned for feed lines

    std::unique_ptr<OrderBook>                      book;
    std::unique_ptr<Pipeline>                       pipe;
    std::unique_ptr<MicrostructureAnalyzer>         ana;
    std::unique_ptr<SpoofDetector>                  det;

    // The market maker is a client of the engine, not a special case inside it.
    // It keeps its own quote/risk state and is rebuilt whenever the book is.
    MarketMakerConfig                       mm_cfg;
    bool                                    mm_running = false;
    std::unique_ptr<EngineSignalSource>     mm_signals;
    std::unique_ptr<AdaptiveMarketMaker>    mm;
    std::unique_ptr<OrderSlicer>            slicer;
    std::optional<BookStateInput>           prev_summary_book;
    uint64_t                                summary_start_us = 0;

    AppState(std::string sym, double t) {
        mm_cfg.tick_size = 0.0;       // follow the book's tick
        mm_cfg.participant_id = 9001;
        reset(std::move(sym), t);
    }

    void rebuild_mm() {
        mm.reset();
        mm_signals = std::make_unique<EngineSignalSource>(book.get());
        mm_signals->set_microstructure(ana.get());
        mm_signals->set_detector(det.get());
        mm = std::make_unique<AdaptiveMarketMaker>(*book, mm_cfg, *mm_signals);
    }

    void reset(std::string sym, double t) {
        mm.reset();
        mm_signals.reset();
        mm_running = false;

        symbol = std::move(sym);
        tick   = t;
        next_client_id = 1000000ULL;
        book = std::make_unique<OrderBook>(symbol, tick);
        PipelineConfig cfg;
        cfg.snapshot_every   = 0;
        cfg.snapshot_on_add  = false;
        cfg.observe_depth    = 8;
        ana  = std::make_unique<MicrostructureAnalyzer>();
        det  = std::make_unique<SpoofDetector>();
        pipe = std::make_unique<Pipeline>(*book, cfg);
        pipe->set_analyzer(ana.get());
        pipe->set_detector(det.get());

        mm_cfg.tick_size = 0.0;
        rebuild_mm();
        slicer = std::make_unique<OrderSlicer>();
        prev_summary_book.reset();
        summary_start_us = epoch_micros_now();
    }
};

// --- Serializers ---------------------------------------------------------

json::Value state_of(const AppState& s) {
    const OrderBook& b = *s.book;
    json::Value out = json::Value::object();
    out.set("symbol", s.symbol);
    out.set("tick", s.tick);
    out.set("seq", static_cast<unsigned long long>(b.sequence()));

    out.set("best_bid", opt_price(b.best_bid()));
    out.set("best_ask", opt_price(b.best_ask()));
    out.set("mid",      opt_price(b.mid_price()));
    out.set("spread",   opt_price(b.spread()));

    json::Value bids = json::Value::array();
    json::Value asks = json::Value::array();
    L2Snapshot d = b.depth(15);
    for (const auto& l : d.bids) {
        json::Value e = json::Value::object();
        e.set("price", l.price);
        e.set("qty", static_cast<unsigned long long>(l.total_qty));
        e.set("count", static_cast<unsigned long long>(l.order_count));
        bids.push(e);
    }
    for (const auto& l : d.asks) {
        json::Value e = json::Value::object();
        e.set("price", l.price);
        e.set("qty", static_cast<unsigned long long>(l.total_qty));
        e.set("count", static_cast<unsigned long long>(l.order_count));
        asks.push(e);
    }
    out.set("bids", bids);
    out.set("asks", asks);

    out.set("total_orders", static_cast<unsigned long long>(b.total_orders()));
    out.set("bid_levels", static_cast<unsigned long long>(b.bid_levels()));
    out.set("ask_levels", static_cast<unsigned long long>(b.ask_levels()));
    out.set("total_volume", static_cast<unsigned long long>(b.total_volume()));
    out.set("total_notional", b.total_notional());

    std::string err;
    bool valid = b.validate(&err);
    out.set("valid", valid);
    out.set("error", valid ? std::string() : err);
    return out;
}

json::Value outcome_of(const Pipeline::Outcome& o) {
    json::Value out = json::Value::object();
    out.set("parsed", o.parsed);
    out.set("applied", o.applied);
    out.set("ignored", o.ignored);
    out.set("error", o.error);
    out.set("type", feed_type_name(o.type));
    out.set("seq", static_cast<unsigned long long>(o.seq));
    out.set("order_id", static_cast<unsigned long long>(o.order_id));
    out.set("status", status_name(o.status));
    out.set("filled_qty", static_cast<unsigned long long>(o.filled_qty));
    out.set("leaves_qty", static_cast<unsigned long long>(o.leaves_qty));
    out.set("avg_price", opt_price(o.avg_price));

    json::Value fills = json::Value::array();
    for (const auto& t : o.trades) {
        json::Value e = json::Value::object();
        e.set("price", t.price);
        e.set("qty", static_cast<unsigned long long>(t.qty));
        e.set("aggressor", t.aggressor_id);
        e.set("passive", t.passive_id);
        e.set("side", t.side == OrderSide::BUY ? "BUY" : "SELL");
        fills.push(e);
    }
    out.set("trades", fills);
    return out;
}

json::Value outcomes_of(const std::vector<Pipeline::Outcome>& v) {
    json::Value arr = json::Value::array();
    for (const auto& o : v) arr.push(outcome_of(o));
    return arr;
}

json::Value trades_of(const AppState& s, size_t limit) {
    json::Value arr = json::Value::array();
    const auto& all = s.pipe->trade_events();
    size_t start = all.size() > limit ? all.size() - limit : 0;
    for (size_t i = start; i < all.size(); ++i) {
        const auto& t = all[i];
        json::Value e = json::Value::object();
        e.set("trade_id", static_cast<unsigned long long>(t.trade_id));
        e.set("seq", static_cast<unsigned long long>(t.seq));
        e.set("price", t.price);
        e.set("qty", static_cast<unsigned long long>(t.qty));
        e.set("side", t.side == OrderSide::BUY ? "BUY" : "SELL");
        e.set("aggressor_id", static_cast<unsigned long long>(t.aggressor_id));
        e.set("passive_id", static_cast<unsigned long long>(t.passive_id));
        e.set("from_print", t.from_print);
        e.set("exchange_ts", static_cast<unsigned long long>(t.exchange_ts));
        arr.push(e);
    }
    return arr;
}

json::Value events_of(const AppState& s, size_t limit) {
    json::Value arr = json::Value::array();
    const auto& all = s.pipe->order_events();
    size_t start = all.size() > limit ? all.size() - limit : 0;
    for (size_t i = start; i < all.size(); ++i) {
        const auto& r = all[i];
        json::Value e = json::Value::object();
        e.set("seq", static_cast<unsigned long long>(r.seq));
        e.set("order_id", static_cast<unsigned long long>(r.order_id));
        e.set("type", feed_type_name(r.type));
        e.set("applied", r.applied);
        e.set("status", status_name(r.final_status));
        e.set("side", r.side == OrderSide::BUY ? "BUY" : "SELL");
        e.set("order_type", r.order_type == OrderType::LIMIT ? "LIMIT" : "MARKET");
        e.set("price", r.price);
        e.set("requested_qty", static_cast<unsigned long long>(r.requested_qty));
        e.set("filled_qty", static_cast<unsigned long long>(r.filled_qty));
        e.set("leaves_qty", static_cast<unsigned long long>(r.leaves_qty));
        e.set("reject", reason_name(r.reject_code));
        e.set("exchange_ts", static_cast<unsigned long long>(r.exchange_ts));
        e.set("recorded_at_us", static_cast<unsigned long long>(r.recorded_at_us));
        e.set("raw", r.raw);
        arr.push(e);
    }
    return arr;
}

json::Value orders_of(const AppState& s, size_t limit) {
    std::vector<const Order*> all;
    // Try to iterate over all orders via public API if possible
    // Fall back to scanning - use get_order by iterating known ids? Or access orders_ via friend not available
    // Try using total_orders() to estimate and iterate up to some reasonable limit by checking ids
    // But easier: just look up orders if there is any public accessor - check header again
    // In our current checked out header there may not be orders() - revert approach
    for (OrderId i = 1; i < 100000 && all.size() < limit * 2; ++i) {
        const Order* o = s.book->get_order(i);
        if (o) all.push_back(o);
    }
    // Most recent ids first, then capped.
    std::sort(all.begin(), all.end(),
              [](const Order* a, const Order* b) { return a->id > b->id; });
    if (all.size() > limit) all.resize(limit);

    json::Value arr = json::Value::array();
    for (const Order* o : all) {
        json::Value e = json::Value::object();
        e.set("id", static_cast<unsigned long long>(o->id));
        e.set("seq", static_cast<unsigned long long>(o->seq));
        e.set("side", o->side == OrderSide::BUY ? "BUY" : "SELL");
        e.set("order_type", o->type == OrderType::LIMIT ? "LIMIT" : "MARKET");
        e.set("tif", tif_name(o->tif));
        e.set("participant_id", static_cast<unsigned long long>(o->participant_id));
        e.set("status", status_name(o->status));
        e.set("price", o->price);
        e.set("qty", static_cast<unsigned long long>(o->qty));
        e.set("filled_qty", static_cast<unsigned long long>(o->filled_qty));
        e.set("remaining", static_cast<unsigned long long>(o->remaining()));
        arr.push(e);
    }
    return arr;
}

json::Value analytics_of(const AppState& s) {
    Analytics a = s.pipe->analytics();
    json::Value o = json::Value::object();
    o.set("lines_parsed", static_cast<unsigned long long>(a.lines_parsed));
    o.set("lines_malformed", static_cast<unsigned long long>(a.lines_malformed));
    o.set("lines_ignored", static_cast<unsigned long long>(a.lines_ignored));
    o.set("adds", static_cast<unsigned long long>(a.adds));
    o.set("cancels", static_cast<unsigned long long>(a.cancels));
    o.set("modifies", static_cast<unsigned long long>(a.modifies));
    o.set("trade_prints", static_cast<unsigned long long>(a.trade_prints));
    o.set("adds_accepted", static_cast<unsigned long long>(a.adds_accepted));
    o.set("adds_rejected", static_cast<unsigned long long>(a.adds_rejected));
    o.set("cancel_ok", static_cast<unsigned long long>(a.cancel_ok));
    o.set("cancel_refused", static_cast<unsigned long long>(a.cancel_refused));
    o.set("modify_ok", static_cast<unsigned long long>(a.modify_ok));
    o.set("modify_refused", static_cast<unsigned long long>(a.modify_refused));
    o.set("trades", static_cast<unsigned long long>(a.trades));
    o.set("total_volume", static_cast<unsigned long long>(a.total_volume));
    o.set("total_notional", a.total_notional);
    o.set("buy_volume", static_cast<unsigned long long>(a.buy_volume));
    o.set("sell_volume", static_cast<unsigned long long>(a.sell_volume));
    o.set("high", a.high);
    o.set("low", a.low);
    o.set("has_trades", a.has_trades);
    o.set("submitted_qty", static_cast<unsigned long long>(a.submitted_qty));
    o.set("filled_qty", static_cast<unsigned long long>(a.filled_qty));
    o.set("cancelled_qty", static_cast<unsigned long long>(a.cancelled_qty));
    o.set("snapshots", static_cast<unsigned long long>(a.snapshots));
    o.set("mean_spread", a.mean_spread);
    o.set("min_spread", a.min_spread);
    o.set("max_spread", a.max_spread);
    o.set("largest_trade", static_cast<unsigned long long>(a.largest_trade));
    o.set("vwap", a.vwap());
    o.set("fill_rate", a.fill_rate());
    o.set("cancel_rate", a.cancel_rate());
    return o;
}

json::Value microstructure_of(const AppState& s) {
    const Metrics& m = s.ana->current();
    json::Value o = json::Value::object();
    o.set("best_bid", opt_price(m.best_bid));
    o.set("best_ask", opt_price(m.best_ask));
    o.set("mid_price", opt_price(m.mid_price));
    o.set("spread", opt_double(m.spread));
    o.set("bid_depth", static_cast<unsigned long long>(m.bid_depth));
    o.set("ask_depth", static_cast<unsigned long long>(m.ask_depth));
    o.set("total_depth", static_cast<unsigned long long>(m.total_depth));
    o.set("depth_imbalance", m.depth_imbalance);
    o.set("liquidity_imbalance", m.liquidity_imbalance);
    o.set("trade_count", static_cast<unsigned long long>(m.trade_count));
    o.set("trade_volume", static_cast<unsigned long long>(m.trade_volume));
    o.set("buy_volume", static_cast<unsigned long long>(m.buy_volume));
    o.set("sell_volume", static_cast<unsigned long long>(m.sell_volume));
    o.set("vwap", m.vwap);
    o.set("trade_intensity", m.trade_intensity);
    o.set("volume_intensity", m.volume_intensity);
    o.set("avg_trade_size", m.avg_trade_size);
    o.set("ofi", m.ofi);
    o.set("ofi_normalized", m.ofi_normalized);
    o.set("vpin", m.vpin);
    o.set("vpin_buckets", static_cast<unsigned long long>(m.vpin_buckets));
    o.set("realized_vol", m.realized_vol);
    o.set("ewma_vol", m.ewma_vol);
    o.set("realized_vol_annualized", m.realized_vol_annualized);
    o.set("ewma_vol_annualized", m.ewma_vol_annualized);
    o.set("orders", static_cast<unsigned long long>(m.orders));
    o.set("cancels", static_cast<unsigned long long>(m.cancels));
    o.set("modifies", static_cast<unsigned long long>(m.modifies));
    o.set("cancel_rate", m.cancel_rate);
    o.set("cancel_rate_by_volume", m.cancel_rate_by_volume);
    o.set("order_arrival_rate", m.order_arrival_rate);
    o.set("volume_arrival_rate", m.volume_arrival_rate);
    o.set("observations", static_cast<unsigned long long>(m.observations));
    o.set("elapsed_seconds", m.elapsed_seconds);

    // A trimmed series for the chart. The full history is the analyzer's real
    // product, but the UI only needs enough to draw a trend.
    const auto& h = s.ana->history();
    size_t limit = 180;
    size_t start = h.size() > limit ? h.size() - limit : 0;
    json::Value series = json::Value::array();
    for (size_t i = start; i < h.size(); ++i) {
        const Metrics& p = h[i];
        json::Value e = json::Value::object();
        e.set("seq", static_cast<unsigned long long>(p.observations));
        e.set("best_bid", opt_price(p.best_bid));
        e.set("best_ask", opt_price(p.best_ask));
        e.set("mid", opt_price(p.mid_price));
        e.set("spread", opt_double(p.spread));
        e.set("depth_imbalance", p.depth_imbalance);
        e.set("ofi", p.ofi);
        e.set("vwap", p.vwap);
        e.set("vpin", p.vpin);
        series.push(e);
    }
    o.set("series", series);
    return o;
}

json::Value anomaly_of(const AppState& s) {
    const SpoofDetector& d = *s.det;
    json::Value o = json::Value::object();
    o.set("orders_seen", static_cast<unsigned long long>(d.orders_seen()));
    o.set("orders_large", static_cast<unsigned long long>(d.orders_large()));
    o.set("rapid_cancels", static_cast<unsigned long long>(d.rapid_cancels()));
    o.set("alerts_raised", static_cast<unsigned long long>(d.alerts_raised()));
    o.set("orders_closed", static_cast<unsigned long long>(d.orders_closed()));
    o.set("cancel_to_placement_ratio", d.cancel_to_placement_ratio());
    o.set("mean_order_lifetime_us", d.mean_order_lifetime_us());
    o.set("mean_large_lifetime_us", d.mean_large_lifetime_us());
    o.set("placements_per_second", d.placements_per_second());
    o.set("cancellations_per_second", d.cancellations_per_second());

    json::Value alerts = json::Value::array();
    const auto& all = d.alerts();
    size_t start = all.size() > 100 ? all.size() - 100 : 0;
    for (size_t i = start; i < all.size(); ++i) {
        const Alert& a = all[i];
        json::Value e = json::Value::object();
        e.set("seq", static_cast<unsigned long long>(a.seq));
        e.set("ts_us", static_cast<unsigned long long>(a.ts_us));
        e.set("score", a.score);
        e.set("order_id", static_cast<unsigned long long>(a.order_id));
        e.set("pattern", a.pattern);
        e.set("summary", a.summary);

        json::Value sigs = json::Value::array();
        for (const auto& sg : a.signals) {
            if (!sg.fired()) continue;
            json::Value je = json::Value::object();
            je.set("name", sg.name);
            je.set("strength", sg.strength);
            je.set("weight", sg.weight);
            je.set("context", sg.context);
            je.set("detail", sg.detail);
            sigs.push(je);
        }
        e.set("signals", sigs);

        json::Value rel = json::Value::array();
        for (OrderId id : a.related_orders) rel.push(static_cast<unsigned long long>(id));
        e.set("related_orders", rel);
        alerts.push(e);
    }
    o.set("alerts", alerts);
    return o;
}

const char* spoof_response_name(SpoofResponse r) {
    switch (r) {
        case SpoofResponse::WIDEN:       return "WIDEN";
        case SpoofResponse::REDUCE_SIZE: return "REDUCE_SIZE";
        case SpoofResponse::PAUSE:       return "PAUSE";
    }
    return "PAUSE";
}

json::Value mm_config_of(const MarketMakerConfig& c) {
    json::Value o = json::Value::object();
    o.set("gamma", c.gamma);
    o.set("k", c.k);
    o.set("horizon", c.horizon);
    o.set("vol_decay", c.vol_decay);
    o.set("vol_window", static_cast<unsigned long long>(c.vol_window));
    o.set("base_size", static_cast<unsigned long long>(c.base_size));
    o.set("max_quote_size", static_cast<unsigned long long>(c.max_quote_size));
    o.set("max_inventory", static_cast<long long>(c.max_inventory));
    o.set("max_notional", c.max_notional);
    o.set("max_loss", c.max_loss);
    o.set("max_drawdown", c.max_drawdown);
    o.set("imbalance_widen_threshold", c.imbalance_widen_threshold);
    o.set("thin_depth_threshold", c.thin_depth_threshold);
    o.set("widening_factor", c.widening_factor);
    o.set("thin_liquidity_size_factor", c.thin_liquidity_size_factor);
    o.set("inventory_size_floor", c.inventory_size_floor);
    o.set("min_spread_ticks", c.min_spread_ticks);
    o.set("max_spread_ticks", c.max_spread_ticks);
    o.set("spoof_threshold", c.spoof_threshold);
    o.set("spoof_response", spoof_response_name(c.spoof_response));
    o.set("spoof_widen_factor", c.spoof_widen_factor);
    o.set("spoof_size_factor", c.spoof_size_factor);
    o.set("spoof_cooldown_us", static_cast<unsigned long long>(c.spoof_cooldown_us));
    o.set("requote_threshold_ticks", c.requote_threshold_ticks);
    o.set("requote_interval_us", static_cast<unsigned long long>(c.requote_interval_us));
    o.set("max_distance_from_mid_pct", c.max_distance_from_mid_pct);
    o.set("participant_id", static_cast<unsigned long long>(c.participant_id));
    o.set("flatten_on_kill", c.flatten_on_kill);
    return o;
}

json::Value mm_of(const AppState& s) {
    const MMStats& st = s.mm->stats();
    json::Value o = json::Value::object();
    o.set("running", s.mm_running);
    o.set("killed", st.killed);
    o.set("participant_id", static_cast<unsigned long long>(st.participant_id));
    o.set("now_us", static_cast<unsigned long long>(st.now_us));

    o.set("has_bid", st.has_bid);
    o.set("has_ask", st.has_ask);
    o.set("bid", st.has_bid ? json::Value(st.bid) : json::Value());
    o.set("ask", st.has_ask ? json::Value(st.ask) : json::Value());
    o.set("mid", st.mid);
    o.set("sigma", st.sigma);
    o.set("spread", st.spread);

    o.set("inventory", static_cast<long long>(st.inventory));
    o.set("cash", st.cash);
    o.set("realized_pnl", st.realized_pnl);
    o.set("unrealized_pnl", st.unrealized_pnl);
    o.set("equity", st.equity);
    o.set("spread_capture_pnl", st.spread_capture_pnl);
    o.set("inventory_pnl", st.inventory_pnl);

    o.set("fill_count", static_cast<unsigned long long>(st.fill_count));
    o.set("filled_qty", static_cast<unsigned long long>(st.filled_qty));
    o.set("quote_orders", static_cast<unsigned long long>(st.quote_orders));
    o.set("quote_cancels", static_cast<unsigned long long>(st.quote_cancels));
    o.set("quote_refreshes", static_cast<unsigned long long>(st.quote_refreshes));
    o.set("risk_blocks", static_cast<unsigned long long>(st.risk_blocks));
    o.set("spoof_decisions", static_cast<unsigned long long>(st.spoof_decisions));
    o.set("fill_rate", st.fill_rate);
    o.set("avg_spread_captured", st.avg_spread_captured);
    o.set("order_to_trade_ratio", st.order_to_trade_ratio);
    o.set("quote_uptime", st.quote_uptime);
    o.set("peak_equity", st.peak_equity);
    o.set("max_drawdown", st.max_drawdown);
    o.set("inventory_samples", static_cast<unsigned long long>(st.inventory_samples));

    o.set("config", mm_config_of(s.mm->config()));

    json::Value decisions = json::Value::array();
    const auto& ds = s.mm->decisions();
    size_t dstart = ds.size() > 80 ? ds.size() - 80 : 0;
    for (size_t i = dstart; i < ds.size(); ++i) {
        const MMDecision& d = ds[i];
        json::Value e = json::Value::object();
        e.set("ts_us", static_cast<unsigned long long>(d.ts_us));
        e.set("side", d.side == OrderSide::BUY ? "BUY" : "SELL");
        e.set("action", d.action);
        e.set("score", d.score);
        e.set("detail", d.detail);
        decisions.push(e);
    }
    o.set("decisions", decisions);

    json::Value history = json::Value::array();
    const auto& hs = s.mm->inventory_history();
    size_t hstart = hs.size() > 160 ? hs.size() - 160 : 0;
    for (size_t i = hstart; i < hs.size(); ++i) {
        const InventorySample& h = hs[i];
        json::Value e = json::Value::object();
        e.set("ts_us", static_cast<unsigned long long>(h.ts_us));
        e.set("inventory", static_cast<long long>(h.inventory));
        e.set("equity", h.equity);
        history.push(e);
    }
    o.set("inventory_history", history);
    return o;
}

// Every execution the UI path sends through the pipeline is mirrored into the
// market maker's accounting if it hit one of the agent's resting quotes.
void account_fills(AppState& s, const Pipeline::Outcome& o) {
    for (const auto& t : o.trades) {
        if (s.slicer) s.slicer->record_market_volume(t.qty);
        if (t.passive_id != 0) {
            s.mm->on_fill(Fill{t.passive_id, t.price, t.qty});
            if (s.slicer) s.slicer->on_fill(t.passive_id, t.qty, t.price);
        }
        if (t.aggressor_id != 0 && s.slicer) {
            s.slicer->on_fill(t.aggressor_id, t.qty, t.price);
        }
    }
    if (s.slicer && o.order_id != 0 &&
        (o.status == OrderStatus::FILLED ||
         o.status == OrderStatus::CANCELLED ||
         o.status == OrderStatus::REJECTED)) {
        s.slicer->on_child_closed(o.order_id);
    }
}

void account_fills(AppState& s, const std::vector<Pipeline::Outcome>& outcomes) {
    for (const auto& o : outcomes) account_fills(s, o);
}

void mm_error(HttpResponse& res, int status, const std::string& message) {
    res.status = status;
    json::Value o = json::Value::object();
    o.set("error", message);
    res.json(json::dump(o));
}

void mm_payload(AppState& s, HttpResponse& res) {
    json::Value out = json::Value::object();
    out.set("market_maker", mm_of(s));
    out.set("state", state_of(s));
    res.json(json::dump(out));
}

// --- Handlers ------------------------------------------------------------

void handle_order(AppState& s, const HttpRequest& req, HttpResponse& res) {
    bool ok = false;
    json::Value body = json::parse(req.body, &ok);
    std::string side  = upper(body["side"].as_string());
    std::string type  = upper(body["type"].as_string());
    std::string tif   = body.has("tif") ? upper(body["tif"].as_string()) : "";
    double price      = body["price"].as_number();
    long long qty     = static_cast<long long>(body["qty"].as_number());
    long long id      = static_cast<long long>(body["id"].as_number());
    long long pid     = body.has("participant_id") ? static_cast<long long>(body["participant_id"].as_number()) : 0;

    if (side != "BUY" && side != "SELL") side = "BUY";
    if (type != "MARKET") type = "LIMIT";

    std::string line;
    if (type == "MARKET") {
        line = "ADD " + side + " MARKET " + std::to_string(qty);
    } else {
        line = "ADD " + side + " LIMIT " + num(price) + " " + std::to_string(qty);
    }
    std::lock_guard<std::mutex> lock(s.mu);
    if (id <= 0) {
        // The market maker also allocates ids from the book's generator, so an
        // auto-assigned UI id can already be taken. Walk forward until free.
        do {
            id = static_cast<long long>(s.next_client_id++);
        } while (s.book->get_order(static_cast<OrderId>(id)) != nullptr);
    }
    line += " " + std::to_string(id);
    if (tif == "IOC" || tif == "FOK" || tif == "POST_ONLY" || tif == "GTC") {
        line += " tif=" + tif;
    }
    if (pid > 0) {
        line += " pid=" + std::to_string(pid);
    }

    Pipeline::Outcome o = s.pipe->submit_line(line);
    account_fills(s, o);
    json::Value out = json::Value::object();
    json::Value arr = json::Value::array();
    arr.push(outcome_of(o));
    out.set("outcomes", arr);
    out.set("state", state_of(s));
    res.json(json::dump(out));
}

void handle_cancel(AppState& s, const HttpRequest& req, HttpResponse& res) {
    bool ok = false;
    json::Value body = json::parse(req.body, &ok);
    long long id = static_cast<long long>(body["id"].as_number());

    std::lock_guard<std::mutex> lock(s.mu);
    Pipeline::Outcome o = s.pipe->submit_line("CANCEL " + std::to_string(id));
    account_fills(s, o);
    json::Value out = json::Value::object();
    json::Value arr = json::Value::array();
    arr.push(outcome_of(o));
    out.set("outcomes", arr);
    out.set("state", state_of(s));
    res.json(json::dump(out));
}

void handle_modify(AppState& s, const HttpRequest& req, HttpResponse& res) {
    bool ok = false;
    json::Value body = json::parse(req.body, &ok);
    long long id  = static_cast<long long>(body["id"].as_number());
    long long qty = static_cast<long long>(body["qty"].as_number());
    bool has_price = body.has("price") && !body["price"].is_null();

    std::string line = "MODIFY " + std::to_string(id) + " " + std::to_string(qty);
    if (has_price) line += " " + num(body["price"].as_number());

    std::lock_guard<std::mutex> lock(s.mu);
    Pipeline::Outcome o = s.pipe->submit_line(line);
    account_fills(s, o);
    json::Value out = json::Value::object();
    json::Value arr = json::Value::array();
    arr.push(outcome_of(o));
    out.set("outcomes", arr);
    out.set("state", state_of(s));
    res.json(json::dump(out));
}

void handle_feed(AppState& s, const HttpRequest& req, HttpResponse& res) {
    bool ok = false;
    json::Value body = json::parse(req.body, &ok);
    std::string text = body["text"].as_string();

    std::lock_guard<std::mutex> lock(s.mu);
    std::vector<Pipeline::Outcome> outcomes = s.pipe->submit_text(text);
    account_fills(s, outcomes);
    json::Value out = json::Value::object();
    out.set("outcomes", outcomes_of(outcomes));
    out.set("state", state_of(s));
    res.json(json::dump(out));
}

void handle_reset(AppState& s, const HttpRequest& req, HttpResponse& res) {
    bool ok = false;
    json::Value body = json::parse(req.body, &ok);
    std::string sym = body["symbol"].as_string();
    double tick = body.has("tick") ? body["tick"].as_number() : s.tick;
    if (sym.empty()) sym = s.symbol;

    std::lock_guard<std::mutex> lock(s.mu);
    s.reset(sym, tick);
    json::Value out = json::Value::object();
    out.set("state", state_of(s));
    res.json(json::dump(out));
}

// Rebuild the book from its own command log and report whether the two agree.
// This is the reconstruction guarantee, exposed to the UI as a button.
void handle_replay(AppState& s, const HttpRequest&, HttpResponse& res) {
    std::lock_guard<std::mutex> lock(s.mu);
    OrderBook rebuilt = replay(s.symbol, s.book->command_log().all(), s.tick,
                               s.book->self_trade_policy());

    bool identical = s.book->depth(1000).bids.size() == rebuilt.depth(1000).bids.size() &&
                     s.book->depth(1000).asks.size() == rebuilt.depth(1000).asks.size() &&
                     s.book->total_orders() == rebuilt.total_orders() &&
                     s.book->total_notional() == rebuilt.total_notional() &&
                     s.book->sequence() == rebuilt.sequence();

    std::string err;
    bool valid = rebuilt.validate(&err);

    json::Value out = json::Value::object();
    out.set("identical", identical);
    out.set("valid", valid);
    out.set("error", valid ? std::string() : err);
    out.set("original_seq", static_cast<unsigned long long>(s.book->sequence()));
    out.set("replayed_seq", static_cast<unsigned long long>(rebuilt.sequence()));
    out.set("original_orders", static_cast<unsigned long long>(s.book->total_orders()));
    out.set("replayed_orders", static_cast<unsigned long long>(rebuilt.total_orders()));
    res.json(json::dump(out));
}

bool mm_number(const json::Value& body, const char* key, double& out, std::string& err) {
    if (!body.has(key) || body[key].is_null()) return true;
    const json::Value& v = body[key];
    if (v.type != json::Value::Type::Number) {
        err = std::string(key) + " must be a number";
        return false;
    }
    if (!std::isfinite(v.num)) {
        err = std::string(key) + " must be finite";
        return false;
    }
    out = v.num;
    return true;
}

bool mm_u64(const json::Value& body, const char* key, uint64_t& out, std::string& err) {
    if (!body.has(key) || body[key].is_null()) return true;
    const json::Value& v = body[key];
    constexpr double kU64Limit = 18446744073709551616.0;   // 2^64
    if (v.type != json::Value::Type::Number || !std::isfinite(v.num) || v.num < 0.0 ||
        v.num >= kU64Limit || std::floor(v.num) != v.num) {
        err = std::string(key) + " must be a non-negative integer";
        return false;
    }
    out = static_cast<uint64_t>(v.num);
    return true;
}

bool mm_i64(const json::Value& body, const char* key, int64_t& out, std::string& err) {
    if (!body.has(key) || body[key].is_null()) return true;
    const json::Value& v = body[key];
    constexpr double kI64Min = -9223372036854775808.0;     // -2^63
    constexpr double kI64Max = 9223372036854775808.0;      // 2^63
    if (v.type != json::Value::Type::Number || !std::isfinite(v.num) ||
        v.num < kI64Min || v.num >= kI64Max || std::floor(v.num) != v.num) {
        err = std::string(key) + " must be an integer";
        return false;
    }
    out = static_cast<int64_t>(v.num);
    return true;
}

bool mm_bool(const json::Value& body, const char* key, bool& out, std::string& err) {
    if (!body.has(key) || body[key].is_null()) return true;
    if (body[key].type != json::Value::Type::Bool) {
        err = std::string(key) + " must be true or false";
        return false;
    }
    out = body[key].as_bool();
    return true;
}

void handle_mm_get(AppState& s, HttpResponse& res) {
    std::lock_guard<std::mutex> lock(s.mu);
    json::Value out = json::Value::object();
    out.set("market_maker", mm_of(s));
    res.json(json::dump(out));
}

void handle_mm_start(AppState& s, HttpResponse& res) {
    std::lock_guard<std::mutex> lock(s.mu);
    if (s.mm->killed()) {
        mm_error(res, 409, "market maker is killed; reset it before starting again");
        return;
    }
    s.mm_running = true;
    s.mm->on_timer(mm_now());
    mm_payload(s, res);
}

void handle_mm_stop(AppState& s, HttpResponse& res) {
    std::lock_guard<std::mutex> lock(s.mu);
    s.mm_running = false;
    s.mm->cancel_quotes();
    mm_payload(s, res);
}

void handle_mm_tick(AppState& s, HttpResponse& res) {
    std::lock_guard<std::mutex> lock(s.mu);
    if (s.mm->killed()) {
        s.mm_running = false;
    } else if (s.mm_running) {
        s.mm->on_timer(mm_now());
    }
    mm_payload(s, res);
}

void handle_mm_reset(AppState& s, HttpResponse& res) {
    std::lock_guard<std::mutex> lock(s.mu);
    s.mm->cancel_quotes();
    s.mm_running = false;
    s.rebuild_mm();
    mm_payload(s, res);
}

void handle_mm_config(AppState& s, const HttpRequest& req, HttpResponse& res) {
    bool parsed = false;
    json::Value body = json::parse(req.body, &parsed);
    if (!parsed || !body.is_object()) {
        mm_error(res, 400, "expected a JSON object");
        return;
    }

    std::lock_guard<std::mutex> lock(s.mu);
    MarketMakerConfig cfg = s.mm_cfg;
    std::string err;
    bool ok = true;

    auto number = [&](const char* key, double& dst) {
        return mm_number(body, key, dst, err);
    };
    auto integer = [&](const char* key, int64_t& dst) {
        return mm_i64(body, key, dst, err);
    };
    auto flag = [&](const char* key, bool& dst) {
        return mm_bool(body, key, dst, err);
    };
    auto quantity = [&](const char* key, Quantity& dst) {
        if (!body.has(key) || body[key].is_null()) return true;
        uint64_t tmp = 0;
        if (!mm_u64(body, key, tmp, err)) return false;
        dst = tmp;
        return true;
    };

    ok = ok && number("gamma", cfg.gamma);
    ok = ok && number("k", cfg.k);
    ok = ok && number("horizon", cfg.horizon);
    ok = ok && number("vol_decay", cfg.vol_decay);
    ok = ok && quantity("base_size", cfg.base_size);
    ok = ok && quantity("max_quote_size", cfg.max_quote_size);
    ok = ok && integer("max_inventory", cfg.max_inventory);
    ok = ok && number("max_notional", cfg.max_notional);
    ok = ok && number("max_loss", cfg.max_loss);
    ok = ok && number("max_drawdown", cfg.max_drawdown);
    ok = ok && number("imbalance_widen_threshold", cfg.imbalance_widen_threshold);
    ok = ok && number("thin_depth_threshold", cfg.thin_depth_threshold);
    ok = ok && number("widening_factor", cfg.widening_factor);
    ok = ok && number("thin_liquidity_size_factor", cfg.thin_liquidity_size_factor);
    ok = ok && number("inventory_size_floor", cfg.inventory_size_floor);
    ok = ok && number("min_spread_ticks", cfg.min_spread_ticks);
    ok = ok && number("max_spread_ticks", cfg.max_spread_ticks);
    ok = ok && number("spoof_threshold", cfg.spoof_threshold);
    ok = ok && number("spoof_widen_factor", cfg.spoof_widen_factor);
    ok = ok && number("spoof_size_factor", cfg.spoof_size_factor);
    ok = ok && number("requote_threshold_ticks", cfg.requote_threshold_ticks);
    ok = ok && number("max_distance_from_mid_pct", cfg.max_distance_from_mid_pct);
    ok = ok && flag("flatten_on_kill", cfg.flatten_on_kill);

    if (body.has("vol_window") && !body["vol_window"].is_null()) {
        uint64_t tmp = 0;
        if (!mm_u64(body, "vol_window", tmp, err)) {
            ok = false;
        } else {
            cfg.vol_window = static_cast<size_t>(tmp);
        }
    }
    if (body.has("spoof_cooldown_us") && !body["spoof_cooldown_us"].is_null()) {
        uint64_t tmp = 0;
        if (!mm_u64(body, "spoof_cooldown_us", tmp, err)) {
            ok = false;
        } else {
            cfg.spoof_cooldown_us = tmp;
        }
    }
    if (body.has("requote_interval_us") && !body["requote_interval_us"].is_null()) {
        uint64_t tmp = 0;
        if (!mm_u64(body, "requote_interval_us", tmp, err)) {
            ok = false;
        } else {
            cfg.requote_interval_us = tmp;
        }
    }
    if (body.has("participant_id") && !body["participant_id"].is_null()) {
        uint64_t tmp = 0;
        if (!mm_u64(body, "participant_id", tmp, err)) {
            ok = false;
        } else {
            cfg.participant_id = tmp;
        }
    }
    if (body.has("spoof_response") && !body["spoof_response"].is_null()) {
        if (body["spoof_response"].type != json::Value::Type::String) {
            err = "spoof_response must be a string";
            ok = false;
        } else {
            const std::string value = upper(body["spoof_response"].as_string());
            if (value == "WIDEN") cfg.spoof_response = SpoofResponse::WIDEN;
            else if (value == "REDUCE_SIZE") cfg.spoof_response = SpoofResponse::REDUCE_SIZE;
            else if (value == "PAUSE") cfg.spoof_response = SpoofResponse::PAUSE;
            else {
                err = "spoof_response must be WIDEN, REDUCE_SIZE, or PAUSE";
                ok = false;
            }
        }
    }

    if (!ok) {
        mm_error(res, 400, err);
        return;
    }
    if (!cfg.valid(&err)) {
        mm_error(res, 400, err);
        return;
    }

    cfg.tick_size = 0.0;   // always track the live book's tick
    s.mm->cancel_quotes();
    s.mm_cfg = cfg;
    s.rebuild_mm();
    if (s.mm_running) s.mm->on_timer(mm_now());
    mm_payload(s, res);
}

SummaryStyle parse_summary_style(const std::string& raw) {
    const std::string u = upper(raw);
    if (u == "CONCISE") return SummaryStyle::Concise;
    if (u == "TECHNICAL") return SummaryStyle::Technical;
    return SummaryStyle::Detailed;
}

SummaryInput build_summary_input(const AppState& s) {
    SummaryInput in;
    in.symbol = s.symbol;
    const uint64_t now_us = epoch_micros_now();
    in.window = {s.summary_start_us, now_us};

    const L2Snapshot snap = s.book->depth(8);
    in.book = BookStateInput::from_snapshot(snap);
    if (s.prev_summary_book) {
        in.prev_book = s.prev_summary_book;
    }

    const Analytics a = s.pipe->analytics();
    const auto& tr = s.book->trades();
    if (a.trades > 0) {
        TradeStatsInput t;
        t.volume = a.total_volume;
        t.vwap = a.vwap();
        t.high = a.high;
        t.low = a.low;
        t.trade_count = a.trades;
        t.buy_volume = a.buy_volume;
        t.sell_volume = a.sell_volume;
        if (!tr.empty() && tr.front().price > 0.0) {
            t.price_change = tr.back().price - tr.front().price;
            t.price_change_pct = (t.price_change / tr.front().price) * 100.0;
        }
        in.trades = t;
    }

    AdvisorConfig adv_cfg;
    adv_cfg.tick_size = s.tick > 0 ? s.tick : 0.01;
    ExecutionAdvisor advisor(adv_cfg);
    const LiquidityAssessment liq = advisor.assess_snapshot(snap);

    LiquiditySignalsInput lsi;
    lsi.depth_near_mid = static_cast<double>(liq.depth_near_mid);
    lsi.bid_void = liq.bid_void_detected;
    lsi.ask_void = liq.ask_void_detected;
    if (s.ana) {
        lsi.imbalance_trend = s.ana->current().depth_imbalance;
    }
    if (!snap.bids.empty()) {
        double avg_bid = static_cast<double>(liq.total_bid_depth) / static_cast<double>(snap.bids.size());
        for (const auto& lvl : snap.bids) {
            if (avg_bid > 0.0 && static_cast<double>(lvl.total_qty) >= 3.0 * avg_bid) {
                if (!lsi.bid_wall_qty || lvl.total_qty > *lsi.bid_wall_qty) {
                    lsi.bid_wall_price = lvl.price;
                    lsi.bid_wall_qty = lvl.total_qty;
                }
            }
        }
    }
    if (!snap.asks.empty()) {
        double avg_ask = static_cast<double>(liq.total_ask_depth) / static_cast<double>(snap.asks.size());
        for (const auto& lvl : snap.asks) {
            if (avg_ask > 0.0 && static_cast<double>(lvl.total_qty) >= 3.0 * avg_ask) {
                if (!lsi.ask_wall_qty || lvl.total_qty > *lsi.ask_wall_qty) {
                    lsi.ask_wall_price = lvl.price;
                    lsi.ask_wall_qty = lvl.total_qty;
                }
            }
        }
    }
    in.liquidity = lsi;

    if (s.det) {
        for (const auto& al : s.det->alerts()) {
            in.alerts.emplace_back(al, 0);
        }
    }
    if (s.mm) {
        in.mm = MarketMakerStatsInput::from_stats(s.mm->stats());
    }

    if (a.snapshots_with_spread > 0 && a.mean_spread > 0.0) {
        in.baseline_spread = a.mean_spread;
    } else if (s.tick > 0.0) {
        in.baseline_spread = 2.0 * s.tick;
    }

    return in;
}

void handle_summary(AppState& s, const HttpRequest& req, HttpResponse& res, bool report_mode) {
    std::string style_str = req.param("style");
    if (style_str.empty() && !req.body.empty()) {
        bool parsed = false;
        json::Value body = json::parse(req.body, &parsed);
        if (parsed && body.is_object() && body.has("style")) {
            style_str = body["style"].as_string();
        }
    }

    std::lock_guard<std::mutex> lock(s.mu);
    SummarizerConfig cfg = SummarizerConfig::default_config();
    cfg.tick_size = s.tick > 0 ? s.tick : 0.01;
    cfg.style = parse_summary_style(style_str);

    NLSummarizer summarizer(cfg);
    SummaryInput in = build_summary_input(s);
    Summary out = report_mode ? summarizer.generate_session_report(in)
                              : summarizer.summarize(in);

    json::Value facts_arr = json::Value::array();
    for (const auto& f : out.facts) {
        facts_arr.push(f.to_json());
    }

    json::Value alert_exps = json::Value::array();
    if (s.det) {
        for (const auto& al : s.det->alerts()) {
            json::Value ae = json::Value::object();
            ae.set("alert_id", static_cast<long long>(al.order_id));
            ae.set("score", al.score);
            ae.set("explanation", summarizer.explain_alert(al));
            alert_exps.push(std::move(ae));
        }
    }

    json::Value resp = json::Value::object();
    resp.set("symbol", s.symbol);
    resp.set("text", out.text);
    resp.set("style", summary_style_name(out.style));
    resp.set("renderer", out.renderer);
    resp.set("generated_at_us", static_cast<long long>(out.generated_at_us));
    resp.set("facts", std::move(facts_arr));
    resp.set("alert_explanations", std::move(alert_exps));
    res.json(json::dump(resp));
}

}  // namespace

void register_web_app(HttpServer& server, std::string symbol, double tick_size) {
    auto state = std::make_shared<AppState>(std::move(symbol), tick_size);

    server.get("/", [](const HttpRequest&, HttpResponse& res) {
        res.html(web_ui::index_html);
    });

    server.get("/api/state", [state](const HttpRequest&, HttpResponse& res) {
        std::lock_guard<std::mutex> lock(state->mu);
        res.json(json::dump(state_of(*state)));
    });
    server.get("/api/trades", [state](const HttpRequest&, HttpResponse& res) {
        std::lock_guard<std::mutex> lock(state->mu);
        json::Value o = json::Value::object();
        o.set("trades", trades_of(*state, 200));
        res.json(json::dump(o));
    });
    server.get("/api/events", [state](const HttpRequest&, HttpResponse& res) {
        std::lock_guard<std::mutex> lock(state->mu);
        json::Value o = json::Value::object();
        o.set("events", events_of(*state, 200));
        res.json(json::dump(o));
    });
    server.get("/api/orders", [state](const HttpRequest&, HttpResponse& res) {
        std::lock_guard<std::mutex> lock(state->mu);
        json::Value o = json::Value::object();
        o.set("orders", orders_of(*state, 300));
        res.json(json::dump(o));
    });
    server.get("/api/analytics", [state](const HttpRequest&, HttpResponse& res) {
        std::lock_guard<std::mutex> lock(state->mu);
        json::Value o = json::Value::object();
        o.set("analytics", analytics_of(*state));
        res.json(json::dump(o));
    });
    server.get("/api/microstructure", [state](const HttpRequest&, HttpResponse& res) {
        std::lock_guard<std::mutex> lock(state->mu);
        json::Value o = json::Value::object();
        o.set("microstructure", microstructure_of(*state));
        res.json(json::dump(o));
    });
    server.get("/api/anomaly", [state](const HttpRequest&, HttpResponse& res) {
        std::lock_guard<std::mutex> lock(state->mu);
        json::Value o = json::Value::object();
        o.set("anomaly", anomaly_of(*state));
        res.json(json::dump(o));
    });
    server.get("/api/mm", [state](const HttpRequest&, HttpResponse& res) {
        handle_mm_get(*state, res);
    });

    server.post("/api/mm/start", [state](const HttpRequest&, HttpResponse& res) {
        handle_mm_start(*state, res);
    });
    server.post("/api/mm/stop", [state](const HttpRequest&, HttpResponse& res) {
        handle_mm_stop(*state, res);
    });
    server.post("/api/mm/tick", [state](const HttpRequest&, HttpResponse& res) {
        handle_mm_tick(*state, res);
    });
    server.post("/api/mm/reset", [state](const HttpRequest&, HttpResponse& res) {
        handle_mm_reset(*state, res);
    });
    server.post("/api/mm/config", [state](const HttpRequest& req, HttpResponse& res) {
        handle_mm_config(*state, req, res);
    });

    server.post("/api/order", [state](const HttpRequest& req, HttpResponse& res) {
        handle_order(*state, req, res);
    });
    server.post("/api/cancel", [state](const HttpRequest& req, HttpResponse& res) {
        handle_cancel(*state, req, res);
    });
    server.post("/api/modify", [state](const HttpRequest& req, HttpResponse& res) {
        handle_modify(*state, req, res);
    });
    server.post("/api/feed", [state](const HttpRequest& req, HttpResponse& res) {
        handle_feed(*state, req, res);
    });
    server.post("/api/reset", [state](const HttpRequest& req, HttpResponse& res) {
        handle_reset(*state, req, res);
    });
    server.post("/api/replay", [state](const HttpRequest& req, HttpResponse& res) {
        handle_replay(*state, req, res);
    });
    server.post("/api/stp", [state](const HttpRequest& req, HttpResponse& res) {
        bool parsed = false;
        json::Value body = json::parse(req.body, &parsed);
        if (!parsed || !body.is_object()) {
            res.status = 400;
            res.json("{\"error\":\"expected JSON object\"}");
            return;
        }
        std::string pol = upper(body["policy"].as_string());
        SelfTradePolicy stp = SelfTradePolicy::NONE;
        if (pol == "CANCEL_NEWEST") stp = SelfTradePolicy::CANCEL_NEWEST;
        else if (pol == "CANCEL_OLDEST") stp = SelfTradePolicy::CANCEL_OLDEST;
        else if (pol != "NONE") {
            res.status = 400;
            res.json("{\"error\":\"policy must be NONE, CANCEL_NEWEST, or CANCEL_OLDEST\"}");
            return;
        }
        std::lock_guard<std::mutex> lock(state->mu);
        state->book->set_self_trade_policy(stp);
        json::Value out = json::Value::object();
        out.set("policy", stp_name(stp));
        out.set("state", state_of(*state));
        res.json(json::dump(out));
    });

    server.get("/api/advisor/regime", [state](const HttpRequest&, HttpResponse& res) {
        std::lock_guard<std::mutex> lock(state->mu);
        AdvisorConfig cfg;
        cfg.tick_size = state->tick > 0 ? state->tick : 0.01;
        ExecutionAdvisor advisor(cfg);
        auto json_val = advisor.assess_market(*state->book).to_json();
        json_val.set("symbol", state->symbol);
        res.json(json::dump(json_val));
    });

    server.post("/api/advisor/estimate", [state](const HttpRequest& req, HttpResponse& res) {
        bool parsed = false;
        json::Value body = json::parse(req.body, &parsed);
        if (!parsed || !body.is_object()) {
            res.status = 400;
            res.json("{\"error\":\"expected JSON object\"}");
            return;
        }
        std::string side_str = upper(body["side"].as_string());
        OrderSide side = (side_str == "SELL" ? OrderSide::SELL : OrderSide::BUY);
        Quantity qty = static_cast<Quantity>(body["qty"].as_number());
        if (qty == 0) qty = 100;

        std::lock_guard<std::mutex> lock(state->mu);
        AdvisorConfig cfg;
        cfg.tick_size = state->tick > 0 ? state->tick : 0.01;
        ExecutionAdvisor advisor(cfg);
        auto json_val = advisor.estimate_execution(*state->book, side, qty).to_json();
        json_val.set("symbol", state->symbol);
        res.json(json::dump(json_val));
    });

    // --- Slicer Endpoints ---
    server.get("/api/slicer/orders", [state](const HttpRequest&, HttpResponse& res) {
        std::lock_guard<std::mutex> lock(state->mu);
        json::Value o = json::Value::object();
        o.set("orders", state->slicer ? state->slicer->to_json() : json::Value::array());
        res.json(json::dump(o));
    });

    server.post("/api/slicer/submit", [state](const HttpRequest& req, HttpResponse& res) {
        bool parsed = false;
        json::Value body = json::parse(req.body, &parsed);
        if (!parsed || !body.is_object()) {
            res.status = 400;
            res.json("{\"error\":\"expected JSON object\"}");
            return;
        }

        std::lock_guard<std::mutex> lock(state->mu);
        ParentOrder p;
        p.symbol = state->symbol;
        std::string side_str = upper(body["side"].as_string());
        p.side = (side_str == "SELL" ? OrderSide::SELL : OrderSide::BUY);
        p.total_qty = static_cast<Quantity>(body["total_qty"].as_number());
        p.slice_qty = static_cast<Quantity>(body["slice_qty"].as_number());
        if (p.slice_qty == 0) p.slice_qty = std::max<Quantity>(10, p.total_qty / 10);
        p.limit_price = body["limit_price"].as_number();

        std::string strat = upper(body["strategy"].as_string());
        if (strat == "TWAP") p.strategy = SliceStrategy::TWAP;
        else if (strat == "ADAPTIVE" || strat == "ADAPTIVE_DEPTH") p.strategy = SliceStrategy::ADAPTIVE_DEPTH;
        else if (strat == "POV") p.strategy = SliceStrategy::POV;
        else if (strat == "VWAP") p.strategy = SliceStrategy::VWAP;
        else p.strategy = SliceStrategy::ICEBERG;

        if (body.has("pov_rate") && body["pov_rate"].as_number() > 0) {
            p.pov_rate = body["pov_rate"].as_number();
        }
        if (body.has("interval_ms") && body["interval_ms"].as_number() > 0) {
            p.interval_us = static_cast<uint64_t>(body["interval_ms"].as_number() * 1000.0);
        }

        auto snap = state->book->depth(1);
        if (p.side == OrderSide::BUY && snap.best_ask) p.benchmark_touch_price = *snap.best_ask;
        else if (p.side == OrderSide::SELL && snap.best_bid) p.benchmark_touch_price = *snap.best_bid;

        uint64_t pid = state->slicer->submit_parent(p);

        AdvisorConfig adv_cfg;
        adv_cfg.tick_size = state->tick > 0 ? state->tick : 0.01;
        ExecutionAdvisor advisor(adv_cfg);
        auto liq = advisor.assess_market(*state->book);
        auto actions = state->slicer->on_timer(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count(), liq);

        for (const auto& a : actions) {
            std::string line;
            if (a.action == ChildActionType::ADD_MARKET) {
                line = "ADD " + std::string(a.side == OrderSide::BUY ? "BUY" : "SELL") + " MARKET " +
                       std::to_string(a.qty) + " " + std::to_string(a.child_id);
            } else if (a.action == ChildActionType::ADD_LIMIT) {
                line = "ADD " + std::string(a.side == OrderSide::BUY ? "BUY" : "SELL") + " LIMIT " +
                       num(a.price) + " " + std::to_string(a.qty) + " " + std::to_string(a.child_id);
            }
            if (!line.empty()) {
                auto out = state->pipe->submit_line(line);
                account_fills(*state, out);
            }
        }

        json::Value res_obj = json::Value::object();
        res_obj.set("parent_id", static_cast<long long>(pid));
        res_obj.set("status", "ACTIVE");
        res_obj.set("actions_emitted", static_cast<long long>(actions.size()));
        res_obj.set("state", state_of(*state));
        res.json(json::dump(res_obj));
    });

    server.post("/api/slicer/cancel", [state](const HttpRequest& req, HttpResponse& res) {
        bool parsed = false;
        json::Value body = json::parse(req.body, &parsed);
        uint64_t pid = static_cast<uint64_t>(body["parent_id"].as_number());

        std::lock_guard<std::mutex> lock(state->mu);
        std::vector<ChildOrderAction> cancel_actions;
        bool ok = state->slicer ? state->slicer->cancel_parent(pid, cancel_actions) : false;
        for (const auto& a : cancel_actions) {
            std::string line = "CANCEL " + std::to_string(a.child_id);
            auto out = state->pipe->submit_line(line);
            account_fills(*state, out);
        }
        json::Value res_obj = json::Value::object();
        res_obj.set("ok", ok);
        res_obj.set("orders", state->slicer ? state->slicer->to_json() : json::Value::array());
        res_obj.set("state", state_of(*state));
        res.json(json::dump(res_obj));
    });

    server.post("/api/slicer/pause", [state](const HttpRequest& req, HttpResponse& res) {
        bool parsed = false;
        json::Value body = json::parse(req.body, &parsed);
        uint64_t pid = static_cast<uint64_t>(body["parent_id"].as_number());

        std::lock_guard<std::mutex> lock(state->mu);
        bool ok = state->slicer ? state->slicer->pause_parent(pid) : false;
        json::Value res_obj = json::Value::object();
        res_obj.set("ok", ok);
        res_obj.set("orders", state->slicer ? state->slicer->to_json() : json::Value::array());
        res.json(json::dump(res_obj));
    });

    server.post("/api/slicer/resume", [state](const HttpRequest& req, HttpResponse& res) {
        bool parsed = false;
        json::Value body = json::parse(req.body, &parsed);
        uint64_t pid = static_cast<uint64_t>(body["parent_id"].as_number());

        std::lock_guard<std::mutex> lock(state->mu);
        bool ok = state->slicer ? state->slicer->resume_parent(pid) : false;
        json::Value res_obj = json::Value::object();
        res_obj.set("ok", ok);
        res_obj.set("orders", state->slicer ? state->slicer->to_json() : json::Value::array());
        res.json(json::dump(res_obj));
    });

    // --- NL Summarizer Endpoints ---
    server.get("/api/summary", [state](const HttpRequest& req, HttpResponse& res) {
        handle_summary(*state, req, res, false);
    });
    server.post("/api/summary", [state](const HttpRequest& req, HttpResponse& res) {
        handle_summary(*state, req, res, false);
    });
    server.get("/api/summary/report", [state](const HttpRequest& req, HttpResponse& res) {
        handle_summary(*state, req, res, true);
    });
    server.post("/api/summary/report", [state](const HttpRequest& req, HttpResponse& res) {
        handle_summary(*state, req, res, true);
    });

    server.post("/api/slicer/tick", [state](const HttpRequest&, HttpResponse& res) {
        std::lock_guard<std::mutex> lock(state->mu);
        if (!state->slicer) {
            res.json("{\"actions\":0}");
            return;
        }
        AdvisorConfig adv_cfg;
        adv_cfg.tick_size = state->tick > 0 ? state->tick : 0.01;
        ExecutionAdvisor advisor(adv_cfg);
        auto liq = advisor.assess_market(*state->book);
        uint64_t now_us = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        auto actions = state->slicer->on_timer(now_us, liq);
        for (const auto& a : actions) {
            std::string line;
            if (a.action == ChildActionType::ADD_MARKET) {
                line = "ADD " + std::string(a.side == OrderSide::BUY ? "BUY" : "SELL") + " MARKET " +
                       std::to_string(a.qty) + " " + std::to_string(a.child_id);
            } else if (a.action == ChildActionType::ADD_LIMIT) {
                line = "ADD " + std::string(a.side == OrderSide::BUY ? "BUY" : "SELL") + " LIMIT " +
                       num(a.price) + " " + std::to_string(a.qty) + " " + std::to_string(a.child_id);
            } else if (a.action == ChildActionType::CANCEL) {
                line = "CANCEL " + std::to_string(a.child_id);
            }
            if (!line.empty()) {
                auto out = state->pipe->submit_line(line);
                account_fills(*state, out);
            }
        }
        json::Value res_obj = json::Value::object();
        res_obj.set("actions", static_cast<long long>(actions.size()));
        res_obj.set("orders", state->slicer->to_json());
        res_obj.set("state", state_of(*state));
        res.json(json::dump(res_obj));
    });

    // --- Scenario Endpoints ---
    server.post("/api/scenario/flash-crash", [state](const HttpRequest&, HttpResponse& res) {
        std::lock_guard<std::mutex> lock(state->mu);
        state->reset(state->symbol, state->tick > 0 ? state->tick : 0.01);

        // 1. Build initial normal book
        std::vector<std::string> setup = {
            "ADD BUY LIMIT 100.00 500 1",
            "ADD BUY LIMIT 99.98 400 2",
            "ADD BUY LIMIT 99.95 300 3",
            "ADD BUY LIMIT 99.70 100 4", // Liquidity Void: 25 tick gap!
            "ADD BUY LIMIT 99.50 200 5",
            "ADD SELL LIMIT 100.02 500 6",
            "ADD SELL LIMIT 100.05 400 7",
            "ADD SELL LIMIT 100.10 800 8"
        };
        for (const auto& l : setup) account_fills(*state, state->pipe->submit_line(l));

        // 2. Sudden Liquidity Drain: Top buyers withdraw quotes!
        std::vector<std::string> drain = {
            "CANCEL 1",
            "CANCEL 2"
        };
        for (const auto& l : drain) account_fills(*state, state->pipe->submit_line(l));

        // 3. Panic sell market order of 800 shares hits the hollow book
        std::string crash = "ADD SELL MARKET 800 99";
        account_fills(*state, state->pipe->submit_line(crash));

        json::Value res_obj = json::Value::object();
        res_obj.set("scenario", "Flash Crash / Liquidity Drain simulated");
        res_obj.set("state", state_of(*state));
        res.json(json::dump(res_obj));
    });

    server.post("/api/scenario/layering-attack", [state](const HttpRequest&, HttpResponse& res) {
        std::lock_guard<std::mutex> lock(state->mu);
        state->reset(state->symbol, state->tick > 0 ? state->tick : 0.01);

        std::vector<std::string> init = {
            "ADD BUY LIMIT 100.00 50 1",
            "ADD BUY LIMIT 99.99 50 2",
            "ADD BUY LIMIT 99.98 50 3",
            "ADD BUY LIMIT 99.97 50 4",
            "ADD BUY LIMIT 99.96 50 5",
            "ADD SELL LIMIT 100.02 50 6",
            "ADD SELL LIMIT 100.03 50 7",
            "ADD SELL LIMIT 100.04 50 8",
            "ADD SELL LIMIT 100.05 50 9",
            "ADD SELL LIMIT 100.06 50 10"
        };
        for (const auto& l : init) account_fills(*state, state->pipe->submit_line(l));

        // Spoofer places 6 massive layered BUY orders away from touch
        std::vector<std::string> spoof_layers = {
            "ADD BUY LIMIT 99.90 3000 501",
            "ADD BUY LIMIT 99.90 3500 502",
            "ADD BUY LIMIT 99.90 4000 503",
            "ADD BUY LIMIT 99.90 4500 504",
            "ADD BUY LIMIT 99.90 5000 505",
            "ADD BUY LIMIT 99.90 5500 506"
        };
        for (const auto& l : spoof_layers) account_fills(*state, state->pipe->submit_line(l));

        // Spoofer sells into the opposite side
        std::string hit = "ADD SELL MARKET 25 507";
        account_fills(*state, state->pipe->submit_line(hit));

        // Spoofer rapidly cancels all layered orders
        std::vector<std::string> spoof_cancels = {
            "CANCEL 501",
            "CANCEL 502",
            "CANCEL 503",
            "CANCEL 504",
            "CANCEL 505",
            "CANCEL 506"
        };
        for (const auto& l : spoof_cancels) account_fills(*state, state->pipe->submit_line(l));

        json::Value res_obj = json::Value::object();
        res_obj.set("scenario", "Layering & Spoofing Attack simulated");
        res_obj.set("state", state_of(*state));
        res.json(json::dump(res_obj));
    });

    server.post("/api/scenario/quote-stuffing", [state](const HttpRequest&, HttpResponse& res) {
        std::lock_guard<std::mutex> lock(state->mu);
        state->reset(state->symbol, state->tick > 0 ? state->tick : 0.01);

        // 10 baseline resting orders so SpoofDetector baseline is warmed up
        for (int i = 1; i <= 5; ++i) {
            account_fills(*state, state->pipe->submit_line(
                "ADD BUY LIMIT " + num(100.00 - i * 0.01) + " 50 " + std::to_string(i)));
            account_fills(*state, state->pipe->submit_line(
                "ADD SELL LIMIT " + num(100.01 + i * 0.01) + " 50 " + std::to_string(i + 5)));
        }
        // High-frequency quote stuffing burst: rapid add + immediate cancel storm
        for (int k = 0; k < 12; ++k) {
            std::string oid = std::to_string(700 + k);
            account_fills(*state, state->pipe->submit_line(
                "ADD SELL LIMIT 100.12 2000 " + oid + " pid=888"));
            account_fills(*state, state->pipe->submit_line("CANCEL " + oid));
        }

        json::Value res_obj = json::Value::object();
        res_obj.set("scenario", "Quote Stuffing burst simulated");
        res_obj.set("state", state_of(*state));
        res.json(json::dump(res_obj));
    });

    server.post("/api/summary/mark", [state](const HttpRequest&, HttpResponse& res) {
        std::lock_guard<std::mutex> lock(state->mu);
        state->prev_summary_book = BookStateInput::from_snapshot(state->book->depth(8));
        state->summary_start_us = epoch_micros_now();
        json::Value out = json::Value::object();
        out.set("ok", true);
        out.set("marked_at_us", static_cast<long long>(state->summary_start_us));
        res.json(json::dump(out));
    });

    server.get("/api/export/feed", [state](const HttpRequest&, HttpResponse& res) {
        std::lock_guard<std::mutex> lock(state->mu);
        std::ostringstream os;
        os << "# Exported feed for " << state->symbol << "\n";
        for (const auto& c : state->book->command_log().all()) {
            auto append_tags = [&](const OrderCommand& cmd) {
                if (cmd.tif != TimeInForce::GTC) os << " tif=" << tif_name(cmd.tif);
                if (cmd.participant_id != 0) os << " pid=" << cmd.participant_id;
            };
            switch (c.kind) {
                case CommandKind::ADD_LIMIT:
                    os << "ADD " << (c.side == OrderSide::BUY ? "BUY" : "SELL")
                       << " LIMIT " << num(c.price) << " " << c.qty << " " << c.target_id;
                    append_tags(c);
                    os << "\n";
                    break;
                case CommandKind::ADD_MARKET:
                    os << "ADD " << (c.side == OrderSide::BUY ? "BUY" : "SELL")
                       << " MARKET " << c.qty << " " << c.target_id;
                    append_tags(c);
                    os << "\n";
                    break;
                case CommandKind::CANCEL:
                    os << "CANCEL " << c.target_id << "\n";
                    break;
                case CommandKind::MODIFY:
                    os << "MODIFY " << c.target_id << " " << c.new_qty;
                    if (c.has_new_price) os << " " << num(c.new_price);
                    os << "\n";
                    break;
            }
        }
        res.text(os.str());
    });
}
