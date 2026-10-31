#include "adaptive_market_maker.hpp"

#include "anomaly.h"
#include "json.h"
#include "microstructure.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <type_traits>

namespace {

constexpr double kEps = 1e-9;
constexpr size_t kMaxDecisions = 10000;
constexpr size_t kMaxInventorySamples = 100000;

uint64_t to_us(Timestamp t) {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            t.time_since_epoch())
            .count());
}

double clamp(double x, double lo, double hi) {
    return std::max(lo, std::min(hi, x));
}

Price floor_to_tick(Price p, Price tick) {
    if (tick <= 0.0) return p;
    return std::floor(p / tick + 1e-7) * tick;
}

Price ceil_to_tick(Price p, Price tick) {
    if (tick <= 0.0) return p;
    return std::ceil(p / tick - 1e-7) * tick;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

const char* side_name(OrderSide s) { return s == OrderSide::BUY ? "BUY" : "SELL"; }

bool parse_bool(const std::string& text, bool& out) {
    const std::string v = lower(trim(text));
    if (v == "1" || v == "true" || v == "yes" || v == "on") { out = true; return true; }
    if (v == "0" || v == "false" || v == "no" || v == "off") { out = false; return true; }
    return false;
}

bool parse_u64(const std::string& text, uint64_t& out) {
    try {
        size_t used = 0;
        const long long v = std::stoll(trim(text), &used);
        if (used != trim(text).size() || v < 0) return false;
        out = static_cast<uint64_t>(v);
        return true;
    } catch (...) {
        return false;
    }
}

bool parse_i64(const std::string& text, int64_t& out) {
    try {
        size_t used = 0;
        const long long v = std::stoll(trim(text), &used);
        if (used != trim(text).size()) return false;
        out = static_cast<int64_t>(v);
        return true;
    } catch (...) {
        return false;
    }
}

bool parse_double(const std::string& text, double& out) {
    try {
        size_t used = 0;
        const double v = std::stod(trim(text), &used);
        if (used != trim(text).size() || !std::isfinite(v)) return false;
        out = v;
        return true;
    } catch (...) {
        return false;
    }
}

bool parse_response(const std::string& text, SpoofResponse& out) {
    std::string v = lower(trim(text));
    std::string compact;
    for (char c : v) if (c != '-' && c != ' ' && c != '_') compact += c;
    if (compact == "widen") { out = SpoofResponse::WIDEN; return true; }
    if (compact == "reducesize" || compact == "reduce") {
        out = SpoofResponse::REDUCE_SIZE;
        return true;
    }
    if (compact == "pause") { out = SpoofResponse::PAUSE; return true; }
    return false;
}

const char* response_name(SpoofResponse r) {
    switch (r) {
        case SpoofResponse::WIDEN: return "widen";
        case SpoofResponse::REDUCE_SIZE: return "reduce_size";
        case SpoofResponse::PAUSE: return "pause";
    }
    return "unknown";
}

// Apply one scalar config entry. Both loaders funnel through here so JSON and
// key-value files cannot drift apart in what they accept.
bool apply_value(MarketMakerConfig& c, const std::string& raw_key,
                 const std::string& value, std::string* err) {
    const std::string k = lower(trim(raw_key));
    auto fail = [&](const std::string& why) {
        if (err) *err = why;
        return false;
    };

    if (k == "gamma") return parse_double(value, c.gamma) ? true : fail("invalid gamma");
    if (k == "k") return parse_double(value, c.k) ? true : fail("invalid k");
    if (k == "horizon" || k == "horizon_seconds")
        return parse_double(value, c.horizon) ? true : fail("invalid horizon");
    if (k == "vol_decay")
        return parse_double(value, c.vol_decay) ? true : fail("invalid vol_decay");
    if (k == "vol_window") {
        uint64_t v = 0;
        if (!parse_u64(value, v)) return fail("invalid vol_window");
        c.vol_window = static_cast<size_t>(v);
        return true;
    }
    if (k == "tick_size")
        return parse_double(value, c.tick_size) ? true : fail("invalid tick_size");
    if (k == "base_size") {
        uint64_t v = 0;
        if (!parse_u64(value, v)) return fail("invalid base_size");
        c.base_size = static_cast<Quantity>(v);
        return true;
    }
    if (k == "max_quote_size") {
        uint64_t v = 0;
        if (!parse_u64(value, v)) return fail("invalid max_quote_size");
        c.max_quote_size = static_cast<Quantity>(v);
        return true;
    }
    if (k == "max_inventory")
        return parse_i64(value, c.max_inventory) ? true : fail("invalid max_inventory");
    if (k == "max_notional")
        return parse_double(value, c.max_notional) ? true : fail("invalid max_notional");
    if (k == "max_loss")
        return parse_double(value, c.max_loss) ? true : fail("invalid max_loss");
    if (k == "max_drawdown")
        return parse_double(value, c.max_drawdown) ? true : fail("invalid max_drawdown");
    if (k == "imbalance_widen_threshold")
        return parse_double(value, c.imbalance_widen_threshold)
                   ? true : fail("invalid imbalance_widen_threshold");
    if (k == "thin_depth_threshold")
        return parse_double(value, c.thin_depth_threshold)
                   ? true : fail("invalid thin_depth_threshold");
    if (k == "widening_factor")
        return parse_double(value, c.widening_factor) ? true : fail("invalid widening_factor");
    if (k == "thin_liquidity_size_factor")
        return parse_double(value, c.thin_liquidity_size_factor)
                   ? true : fail("invalid thin_liquidity_size_factor");
    if (k == "inventory_size_floor")
        return parse_double(value, c.inventory_size_floor)
                   ? true : fail("invalid inventory_size_floor");
    if (k == "min_spread_ticks")
        return parse_double(value, c.min_spread_ticks) ? true : fail("invalid min_spread_ticks");
    if (k == "max_spread_ticks")
        return parse_double(value, c.max_spread_ticks) ? true : fail("invalid max_spread_ticks");
    if (k == "spoof_threshold")
        return parse_double(value, c.spoof_threshold) ? true : fail("invalid spoof_threshold");
    if (k == "spoof_response")
        return parse_response(value, c.spoof_response) ? true : fail("invalid spoof_response");
    if (k == "spoof_widen_factor")
        return parse_double(value, c.spoof_widen_factor)
                   ? true : fail("invalid spoof_widen_factor");
    if (k == "spoof_size_factor")
        return parse_double(value, c.spoof_size_factor)
                   ? true : fail("invalid spoof_size_factor");
    if (k == "spoof_cooldown_us") {
        if (!parse_u64(value, c.spoof_cooldown_us)) return fail("invalid spoof_cooldown_us");
        return true;
    }
    if (k == "requote_threshold_ticks")
        return parse_double(value, c.requote_threshold_ticks)
                   ? true : fail("invalid requote_threshold_ticks");
    if (k == "requote_interval_us") {
        if (!parse_u64(value, c.requote_interval_us)) return fail("invalid requote_interval_us");
        return true;
    }
    if (k == "max_distance_from_mid_pct")
        return parse_double(value, c.max_distance_from_mid_pct)
                   ? true : fail("invalid max_distance_from_mid_pct");
    if (k == "participant_id") {
        if (!parse_u64(value, c.participant_id)) return fail("invalid participant_id");
        return true;
    }
    if (k == "flatten_on_kill") {
        if (!parse_bool(value, c.flatten_on_kill)) return fail("invalid flatten_on_kill");
        return true;
    }
    return fail("unknown config key: " + raw_key);
}

std::optional<std::string> json_scalar(const json::Value& v) {
    switch (v.type) {
        case json::Value::Type::Number: return json::number_to_string(v.num);
        case json::Value::Type::String: return v.str;
        case json::Value::Type::Bool:   return v.b ? std::string("true") : std::string("false");
        default: return std::nullopt;
    }
}

}  // namespace

// --- Signal adapter -------------------------------------------------------

LiquidityView EngineSignalSource::liquidity() const {
    LiquidityView v;

    if (micro_) {
        const Metrics& m = micro_->current();
        v.depth_near_mid = static_cast<double>(m.bid_depth + m.ask_depth);
        v.imbalance = m.depth_imbalance;
    }

    if (!book_) return v;

    const L2Snapshot snap = book_->depth(10);
    // The analyzer only has numbers after it has seen an observation. Until
    // then -- and whenever its chosen depth is empty -- fall back to the book,
    // so a freshly started web session does not look artificially thin.
    if (!micro_ || v.depth_near_mid <= 0.0) {
        double bd = 0.0, ad = 0.0;
        for (const auto& l : snap.bids) bd += static_cast<double>(l.total_qty);
        for (const auto& l : snap.asks) ad += static_cast<double>(l.total_qty);
        v.depth_near_mid = bd + ad;
        v.imbalance = (bd + ad > 0.0) ? (bd - ad) / (bd + ad) : 0.0;
    }

    for (const auto& l : snap.bids)
        v.bid_wall = std::max(v.bid_wall, static_cast<double>(l.total_qty));
    for (const auto& l : snap.asks)
        v.ask_wall = std::max(v.ask_wall, static_cast<double>(l.total_qty));

    Price tick = book_->tick_size();
    if (tick <= 0.0) {
        tick = snap.mid_price ? *snap.mid_price * 0.001 : 0.01;
    }

    auto has_void = [tick](const std::vector<PriceLevel>& levels) {
        for (size_t i = 1; i < levels.size(); ++i) {
            const Price gap = std::fabs(levels[i - 1].price - levels[i].price);
            if (gap > 3.0 * tick) return true;
        }
        return false;
    };
    v.bid_void = has_void(snap.bids);
    v.ask_void = has_void(snap.asks);
    return v;
}

double EngineSignalSource::spoofing_score(OrderSide side) const {
    if (!detector_) return 0.0;

    const auto& alerts = detector_->alerts();
    const size_t start = alerts.size() > 32 ? alerts.size() - 32 : 0;
    double best = 0.0;

    for (size_t i = start; i < alerts.size(); ++i) {
        const Alert& a = alerts[i];
        bool matches = false;

        const OrderProfile* p = detector_->profile(a.order_id);
        if (p && p->side == side) matches = true;

        if (!matches) {
            for (OrderId id : a.related_orders) {
                const OrderProfile* rp = detector_->profile(id);
                if (rp && rp->side == side) { matches = true; break; }
            }
        }
        if (matches) best = std::max(best, a.score);
    }
    return best;
}

// --- Configuration --------------------------------------------------------

bool MarketMakerConfig::valid(std::string* err) const {
    auto fail = [&](const std::string& why) {
        if (err) *err = why;
        return false;
    };

    if (!(gamma > 0.0) || !std::isfinite(gamma)) return fail("gamma must be > 0");
    if (!(k > 0.0) || !std::isfinite(k)) return fail("k must be > 0");
    if (!(horizon > 0.0) || !std::isfinite(horizon)) return fail("horizon must be > 0");
    if (!(vol_decay > 0.0 && vol_decay < 1.0)) return fail("vol_decay must be in (0, 1)");
    if (tick_size < 0.0 || !std::isfinite(tick_size)) return fail("tick_size must be >= 0");
    if (base_size == 0) return fail("base_size must be > 0");
    if (max_quote_size == 0) return fail("max_quote_size must be > 0");
    if (max_inventory <= 0) return fail("max_inventory must be > 0");
    if (!(max_notional > 0.0) || !std::isfinite(max_notional))
        return fail("max_notional must be > 0");
    if (!(max_loss > 0.0) || !std::isfinite(max_loss)) return fail("max_loss must be > 0");
    if (max_drawdown < 0.0 || !std::isfinite(max_drawdown))
        return fail("max_drawdown must be >= 0");
    if (imbalance_widen_threshold < 0.0 || imbalance_widen_threshold > 1.0)
        return fail("imbalance_widen_threshold must be in [0, 1]");
    if (thin_depth_threshold < 0.0) return fail("thin_depth_threshold must be >= 0");
    if (widening_factor < 1.0) return fail("widening_factor must be >= 1");
    if (!(thin_liquidity_size_factor > 0.0 && thin_liquidity_size_factor <= 1.0))
        return fail("thin_liquidity_size_factor must be in (0, 1]");
    if (inventory_size_floor < 0.0 || inventory_size_floor > 1.0)
        return fail("inventory_size_floor must be in [0, 1]");
    if (min_spread_ticks < 0.0) return fail("min_spread_ticks must be >= 0");
    if (max_spread_ticks <= 0.0 || max_spread_ticks < min_spread_ticks)
        return fail("max_spread_ticks must be > 0 and >= min_spread_ticks");
    if (spoof_threshold < 0.0 || spoof_threshold > 100.0)
        return fail("spoof_threshold must be in [0, 100]");
    if (spoof_widen_factor < 1.0) return fail("spoof_widen_factor must be >= 1");
    if (!(spoof_size_factor > 0.0 && spoof_size_factor <= 1.0))
        return fail("spoof_size_factor must be in (0, 1]");
    if (requote_threshold_ticks < 0.0) return fail("requote_threshold_ticks must be >= 0");
    if (requote_interval_us == 0) return fail("requote_interval_us must be > 0");
    if (!(max_distance_from_mid_pct > 0.0 && max_distance_from_mid_pct <= 1.0))
        return fail("max_distance_from_mid_pct must be in (0, 1]");
    return true;
}

std::optional<MarketMakerConfig> MarketMakerConfig::from_json(const std::string& text,
                                                               std::string* err) {
    bool ok = false;
    const json::Value root = json::parse(text, &ok);
    if (!ok || !root.is_object()) {
        if (err) *err = "not a JSON object";
        return std::nullopt;
    }

    MarketMakerConfig c;
    for (const auto& [key, value] : root.obj) {
        auto scalar = json_scalar(value);
        if (!scalar) {
            if (err) *err = "config value for '" + key + "' must be a scalar";
            return std::nullopt;
        }
        if (!apply_value(c, key, *scalar, err)) return std::nullopt;
    }

    if (!c.valid(err)) return std::nullopt;
    return c;
}

std::optional<MarketMakerConfig> MarketMakerConfig::from_key_value(const std::string& text,
                                                                    std::string* err) {
    MarketMakerConfig c;
    std::istringstream in(text);
    std::string line;
    size_t line_no = 0;

    while (std::getline(in, line)) {
        ++line_no;
        const size_t hash = line.find('#');
        if (hash != std::string::npos) line = line.substr(0, hash);
        line = trim(line);
        if (line.empty()) continue;

        size_t sep = line.find('=');
        if (sep == std::string::npos) sep = line.find(':');
        if (sep == std::string::npos) {
            sep = line.find_first_of(" \t");
        }
        if (sep == std::string::npos) {
            if (err) *err = "line " + std::to_string(line_no) + ": expected key = value";
            return std::nullopt;
        }

        const std::string key = trim(line.substr(0, sep));
        const std::string value = trim(line.substr(sep + 1));
        std::string why;
        if (!apply_value(c, key, value, &why)) {
            if (err) *err = "line " + std::to_string(line_no) + ": " + why;
            return std::nullopt;
        }
    }

    if (!c.valid(err)) return std::nullopt;
    return c;
}

std::optional<MarketMakerConfig> MarketMakerConfig::load(const std::string& path,
                                                          std::string* err) {
    std::ifstream in(path);
    if (!in) {
        if (err) *err = "cannot open config file: " + path;
        return std::nullopt;
    }

    std::ostringstream buffer;
    buffer << in.rdbuf();
    const std::string text = buffer.str();

    size_t i = 0;
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;

    const bool looks_json = i < text.size() && text[i] == '{';
    const bool json_ext = path.size() >= 5 &&
                          lower(path.substr(path.size() - 5)) == ".json";
    if (looks_json || json_ext) return from_json(text, err);
    return from_key_value(text, err);
}

// --- Construction and model ----------------------------------------------

AdaptiveMarketMaker::AdaptiveMarketMaker(OrderBook& book, MarketMakerConfig cfg,
                                         ISignalSource& signals)
    : book_(book), cfg_(cfg), signals_(signals) {
    std::string err;
    if (!cfg_.valid(&err)) {
        throw std::invalid_argument("invalid MarketMakerConfig: " + err);
    }

    tick_ = cfg_.tick_size > 0.0 ? cfg_.tick_size : book_.tick_size();
    if (tick_ <= 0.0) tick_ = 0.01;

    decisions_.reserve(64);
    inventory_history_.reserve(1024);
    sq_returns_.reserve(cfg_.vol_window ? cfg_.vol_window : 1024);

    update_market_state();
    refresh_stats();
}

Price AdaptiveMarketMaker::reservation_price(Price mid, int64_t inventory,
                                              double sigma, double gamma,
                                              double horizon) {
    return mid - static_cast<double>(inventory) * gamma * sigma * sigma * horizon;
}

double AdaptiveMarketMaker::optimal_spread(double sigma, double gamma, double k,
                                           double horizon) {
    if (!(gamma > 0.0) || !(k > 0.0)) return 0.0;
    const double risk = gamma * sigma * sigma * horizon;
    const double liquidity = (2.0 / gamma) * std::log1p(gamma / k);
    return std::max(0.0, risk + liquidity);
}

Price AdaptiveMarketMaker::reservation_price() const {
    return reservation_price(mid_, inventory_, sigma_, cfg_.gamma, cfg_.horizon);
}

double AdaptiveMarketMaker::model_spread() const {
    const double base = optimal_spread(sigma_, cfg_.gamma, cfg_.k, cfg_.horizon);
    const double lo = cfg_.min_spread_ticks * tick_;
    const double hi = cfg_.max_spread_ticks * tick_;
    return clamp(base, lo, hi);
}

// --- Clock and market state ----------------------------------------------

void AdaptiveMarketMaker::advance_clock(uint64_t now_us) {
    if (!clock_started_) {
        clock_started_ = true;
        session_start_us_ = now_us;
        last_clock_us_ = now_us;
        now_us_ = now_us;
        return;
    }

    if (now_us < last_clock_us_) now_us = last_clock_us_;   // monotonic
    const uint64_t dt = now_us - last_clock_us_;
    if (bid_quote_.active || ask_quote_.active) quoted_us_ += dt;

    last_clock_us_ = now_us;
    now_us_ = now_us;
}

void AdaptiveMarketMaker::update_mid(Price mid) {
    if (!(mid > 0.0) || !std::isfinite(mid)) return;

    if (have_mid_ && mid_ > 0.0 && mid != mid_) {
        const double r = std::log(mid / mid_);
        const double r2 = r * r;

        if (cfg_.vol_window == 0) {
            sq_returns_.push_back(r2);
        } else if (sq_returns_.size() < cfg_.vol_window) {
            sq_returns_.push_back(r2);
        } else {
            sq_returns_[sq_return_pos_] = r2;
            sq_return_pos_ = (sq_return_pos_ + 1) % cfg_.vol_window;
            sq_returns_full_ = true;
        }

        ++return_count_;
        ewma_variance_ = (return_count_ == 1)
                             ? r2
                             : cfg_.vol_decay * ewma_variance_ +
                                   (1.0 - cfg_.vol_decay) * r2;
        sigma_ = std::sqrt(std::max(0.0, ewma_variance_));
    }

    prev_mid_ = mid_;
    mid_ = mid;
    have_mid_ = true;
}

void AdaptiveMarketMaker::update_market_state() {
    const std::optional<Price> bid = book_.best_bid();
    const std::optional<Price> ask = book_.best_ask();

    have_bid_ = bid.has_value();
    have_ask_ = ask.has_value();
    if (have_bid_) best_bid_ = *bid;
    if (have_ask_) best_ask_ = *ask;

    if (have_bid_ && have_ask_) {
        update_mid((best_bid_ + best_ask_) / 2.0);
    }
}

void AdaptiveMarketMaker::refresh_signals() {
    liq_ = signals_.liquidity();
    spoof_score_[0] = signals_.spoofing_score(OrderSide::BUY);
    spoof_score_[1] = signals_.spoofing_score(OrderSide::SELL);
}

void AdaptiveMarketMaker::update_spoof_state() {
    for (OrderSide side : {OrderSide::BUY, OrderSide::SELL}) {
        const size_t idx = (side == OrderSide::BUY) ? 0 : 1;
        const double score = spoof_score_[idx];
        const bool high = score >= cfg_.spoof_threshold;

        if (high) {
            const bool rearm = !spoof_active_[idx] ||
                               (cfg_.spoof_response == SpoofResponse::PAUSE &&
                                now_us_ >= spoof_cooldown_until_us_[idx]);
            if (rearm) {
                spoof_active_[idx] = true;
                if (cfg_.spoof_response == SpoofResponse::PAUSE) {
                    spoof_cooldown_until_us_[idx] = now_us_ + cfg_.spoof_cooldown_us;
                }
                std::ostringstream detail;
                detail << "score " << std::fixed << std::setprecision(1) << score
                       << " >= " << cfg_.spoof_threshold << "; policy "
                       << response_name(cfg_.spoof_response);
                record_decision(side, response_name(cfg_.spoof_response), score,
                                detail.str());
            }
        } else if (spoof_active_[idx]) {
            spoof_active_[idx] = false;
            record_decision(side, "recover", score, "score below threshold");
        }
    }
}

// --- Quote bookkeeping ----------------------------------------------------

void AdaptiveMarketMaker::remember_own(OrderId id) {
    if (id == 0) return;
    own_recent_[own_pos_] = id;
    own_pos_ = (own_pos_ + 1) % kOwnHistory;
}

bool AdaptiveMarketMaker::is_own(OrderId id) const {
    if (id == 0) return false;
    for (OrderId x : own_recent_) if (x == id) return true;
    return false;
}

AdaptiveMarketMaker::LiveQuote* AdaptiveMarketMaker::quote_for(OrderSide side) {
    return side == OrderSide::BUY ? &bid_quote_ : &ask_quote_;
}

const AdaptiveMarketMaker::LiveQuote* AdaptiveMarketMaker::quote_for(OrderSide side) const {
    return side == OrderSide::BUY ? &bid_quote_ : &ask_quote_;
}

void AdaptiveMarketMaker::cancel_quote(LiveQuote& q) {
    if (!q.active || q.id == 0) return;
    if (book_.cancel_order(q.id)) ++quote_cancels_;
    q.active = false;
    q.id = 0;
    q.qty = 0;
}

bool AdaptiveMarketMaker::side_paused(OrderSide side) const {
    if (cfg_.spoof_response != SpoofResponse::PAUSE) return false;
    const size_t idx = (side == OrderSide::BUY) ? 0 : 1;
    return spoof_active_[idx] && now_us_ < spoof_cooldown_until_us_[idx];
}

Quantity AdaptiveMarketMaker::desired_size(OrderSide side, Price price) const {
    if (price <= 0.0) return 0;

    const double inv_frac =
        cfg_.max_inventory > 0
            ? std::min(1.0, static_cast<double>(std::abs(inventory_)) /
                                static_cast<double>(cfg_.max_inventory))
            : 1.0;
    const double inv_scale = std::max(cfg_.inventory_size_floor, 1.0 - inv_frac);
    const double liq_scale =
        (liq_.depth_near_mid < cfg_.thin_depth_threshold)
            ? cfg_.thin_liquidity_size_factor
            : 1.0;
    const size_t idx = (side == OrderSide::BUY) ? 0 : 1;
    const double spoof_scale =
        (cfg_.spoof_response == SpoofResponse::REDUCE_SIZE && spoof_active_[idx])
            ? cfg_.spoof_size_factor
            : 1.0;

    double qty = static_cast<double>(cfg_.base_size) * inv_scale * liq_scale * spoof_scale;
    qty = std::min(qty, static_cast<double>(cfg_.max_quote_size));

    const double cap_units =
        (side == OrderSide::BUY)
            ? static_cast<double>(cfg_.max_inventory - inventory_)
            : static_cast<double>(cfg_.max_inventory + inventory_);
    if (cap_units <= 0.0) return 0;

    const double max_abs_units = cfg_.max_notional / price;
    const double notional_units =
        (side == OrderSide::BUY)
            ? max_abs_units - static_cast<double>(inventory_)
            : max_abs_units + static_cast<double>(inventory_);
    if (notional_units <= 0.0) return 0;

    qty = std::min(qty, cap_units);
    qty = std::min(qty, notional_units);

    if (qty < 1.0) return 0;
    return static_cast<Quantity>(std::floor(qty));
}

void AdaptiveMarketMaker::post_quote(OrderSide side, Price price, Quantity qty) {
    if (qty == 0 || price <= 0.0) return;

    const ExecutionReport rep = book_.add_limit_order(side, price, qty);
    ++quote_orders_;
    posted_qty_ += qty;

    if (!rep.accepted()) {
        ++risk_blocks_;
        return;
    }

    remember_own(rep.order_id);

    // A marketable quote is not supposed to happen after the crossing guards,
    // but if the book moved under us the fill must still be accounted for.
    for (const Fill& f : rep.fills) {
        apply_fill(side, f.price, f.qty, false);
    }

    LiveQuote& q = *quote_for(side);
    const Order* order = book_.get_order(rep.order_id);
    if (rep.leaves_qty > 0 && order && order->is_resting()) {
        q.id = rep.order_id;
        q.price = price;
        q.qty = rep.leaves_qty;
        q.active = true;
        q.posted_us = now_us_;
    } else {
        q.active = false;
        q.id = 0;
        q.qty = 0;
    }

    if (!killed_) check_kill_switch();
}

// --- Accounting -----------------------------------------------------------

void AdaptiveMarketMaker::apply_fill(OrderSide our_side, Price price, Quantity qty,
                                      bool passive) {
    if (qty == 0 || !(price > 0.0)) return;

    const int64_t signed_qty =
        (our_side == OrderSide::BUY) ? static_cast<int64_t>(qty)
                                     : -static_cast<int64_t>(qty);
    const int64_t old_qty = inventory_;
    const int64_t new_qty = old_qty + signed_qty;

    // Cash moves opposite to the position: buying spends cash, selling raises it.
    cash_ -= static_cast<double>(signed_qty) * price;

    if (old_qty == 0 ||
        (old_qty > 0 && signed_qty > 0) ||
        (old_qty < 0 && signed_qty < 0)) {
        // Opening or adding: blend the entry price.
        const double old_abs = static_cast<double>(std::abs(old_qty));
        const double new_abs = static_cast<double>(std::abs(new_qty));
        if (new_abs > 0.0) {
            avg_cost_ = (avg_cost_ * old_abs + price * static_cast<double>(qty)) / new_abs;
        }
    } else {
        // Reducing or closing: realise against the running entry price.
        const int64_t closing =
            std::min<int64_t>(std::abs(old_qty), static_cast<int64_t>(qty));
        if (old_qty > 0) {
            realized_pnl_ += (price - avg_cost_) * static_cast<double>(closing);
        } else {
            realized_pnl_ += (avg_cost_ - price) * static_cast<double>(closing);
        }

        // A fill larger than the position flips it; the remainder opens at the
        // fill price, not at the old average.
        if (static_cast<int64_t>(qty) > std::abs(old_qty)) {
            avg_cost_ = price;
        } else if (new_qty == 0) {
            avg_cost_ = 0.0;
        }
    }

    inventory_ = new_qty;

    if (passive) {
        const double mark = have_mid_ ? mid_ : price;
        if (our_side == OrderSide::BUY) {
            spread_capture_pnl_ += (mark - price) * static_cast<double>(qty);
        } else {
            spread_capture_pnl_ += (price - mark) * static_cast<double>(qty);
        }
    }

    ++fill_count_;
    filled_qty_ += qty;

    // Keep the live quote's remaining size in step with the engine.
    LiveQuote& q = *quote_for(our_side);
    if (q.active) {
        const Order* order = book_.get_order(q.id);
        if (!order || !order->is_resting()) {
            q.active = false;
            q.id = 0;
            q.qty = 0;
        } else {
            q.qty = order->remaining();
        }
    }

    record_inventory();
}

void AdaptiveMarketMaker::on_fill(const Fill& f) {
    if (f.qty == 0) return;

    OrderSide side;
    if (bid_quote_.active && bid_quote_.id == f.resting_id) {
        side = OrderSide::BUY;
    } else if (ask_quote_.active && ask_quote_.id == f.resting_id) {
        side = OrderSide::SELL;
    } else {
        const Order* order = book_.get_order(f.resting_id);
        if (!order || !is_own(f.resting_id)) return;
        side = order->side;
    }

    apply_fill(side, f.price, f.qty, true);
    if (!killed_) check_kill_switch();
    refresh_stats();
}

// --- Events and snapshots -------------------------------------------------

void AdaptiveMarketMaker::on_event(const Event& e) {
    uint64_t ts = 0;
    std::visit([&](const auto& x) {
        using T = std::decay_t<decltype(x)>;
        if constexpr (std::is_same_v<T, TradeEvent>) {
            ts = to_us(x.trade.timestamp);
        } else {
            ts = to_us(x.timestamp);
        }
    }, e);

    advance_clock(ts);

    std::visit([&](const auto& x) {
        using T = std::decay_t<decltype(x)>;

        if constexpr (std::is_same_v<T, OrderFilled>) {
            if (bid_quote_.active && bid_quote_.id == x.id) {
                if (x.remaining_qty == 0) {
                    bid_quote_.active = false;
                    bid_quote_.id = 0;
                    bid_quote_.qty = 0;
                } else {
                    bid_quote_.qty = x.remaining_qty;
                }
            }
            if (ask_quote_.active && ask_quote_.id == x.id) {
                if (x.remaining_qty == 0) {
                    ask_quote_.active = false;
                    ask_quote_.id = 0;
                    ask_quote_.qty = 0;
                } else {
                    ask_quote_.qty = x.remaining_qty;
                }
            }
        } else if constexpr (std::is_same_v<T, OrderCancelled>) {
            if (bid_quote_.active && bid_quote_.id == x.id) {
                bid_quote_.active = false;
                bid_quote_.id = 0;
                bid_quote_.qty = 0;
            }
            if (ask_quote_.active && ask_quote_.id == x.id) {
                ask_quote_.active = false;
                ask_quote_.id = 0;
                ask_quote_.qty = 0;
            }
        } else if constexpr (std::is_same_v<T, OrderModified>) {
            if (bid_quote_.active && bid_quote_.id == x.id) {
                bid_quote_.price = x.new_price;
                bid_quote_.qty = x.new_qty;
            }
            if (ask_quote_.active && ask_quote_.id == x.id) {
                ask_quote_.price = x.new_price;
                ask_quote_.qty = x.new_qty;
            }
        } else if constexpr (std::is_same_v<T, OrderRejected>) {
            if (bid_quote_.id == x.id) {
                bid_quote_.active = false;
                bid_quote_.id = 0;
                bid_quote_.qty = 0;
            }
            if (ask_quote_.id == x.id) {
                ask_quote_.active = false;
                ask_quote_.id = 0;
                ask_quote_.qty = 0;
            }
        }
    }, e);

    update_market_state();
    check_kill_switch();
    refresh_stats();
}

void AdaptiveMarketMaker::on_snapshot(const L2Snapshot& snapshot, Timestamp now) {
    advance_clock(to_us(now));

    if (snapshot.best_bid) { have_bid_ = true; best_bid_ = *snapshot.best_bid; }
    if (snapshot.best_ask) { have_ask_ = true; best_ask_ = *snapshot.best_ask; }

    if (snapshot.mid_price) {
        update_mid(*snapshot.mid_price);
    } else if (snapshot.best_bid && snapshot.best_ask) {
        update_mid((*snapshot.best_bid + *snapshot.best_ask) / 2.0);
    }

    check_kill_switch();
    refresh_stats();
}

// --- Risk ----------------------------------------------------------------

Price AdaptiveMarketMaker::mark_price() const {
    if (have_mid_ && mid_ > 0.0) return mid_;
    if (inventory_ != 0 && avg_cost_ > 0.0) return avg_cost_;
    return 0.0;
}

void AdaptiveMarketMaker::check_kill_switch() {
    if (killed_) return;

    const double mark = mark_price();
    const double equity = cash_ + static_cast<double>(inventory_) * mark;

    peak_equity_ = std::max(peak_equity_, equity);
    const double dd = peak_equity_ - equity;
    max_drawdown_ = std::max(max_drawdown_, dd);

    const bool loss_breach = cfg_.max_loss > 0.0 && equity <= -cfg_.max_loss;
    const bool dd_breach = cfg_.max_drawdown > 0.0 && dd >= cfg_.max_drawdown;

    if (loss_breach || dd_breach) {
        trigger_kill(loss_breach ? "max loss" : "max drawdown");
    }
}

void AdaptiveMarketMaker::trigger_kill(const std::string& reason) {
    if (killed_) return;
    killed_ = true;

    cancel_quote(bid_quote_);
    cancel_quote(ask_quote_);

    {
        std::ostringstream detail;
        detail << "kill switch: " << reason;
        record_decision(OrderSide::BUY, "kill", 0.0, detail.str());
    }

    if (cfg_.flatten_on_kill && inventory_ != 0) {
        const OrderSide side = inventory_ > 0 ? OrderSide::SELL : OrderSide::BUY;
        const Quantity qty = static_cast<Quantity>(std::abs(inventory_));
        const ExecutionReport rep = book_.add_market_order(side, qty);
        for (const Fill& f : rep.fills) {
            apply_fill(side, f.price, f.qty, false);
        }
    }

    record_inventory();
    refresh_stats();
}

// --- Timer and quoting ----------------------------------------------------

void AdaptiveMarketMaker::on_timer(Timestamp now) {
    advance_clock(to_us(now));
    update_market_state();
    refresh_signals();
    update_spoof_state();

    check_kill_switch();
    if (killed_) {
        refresh_stats();
        return;
    }

    // Hard position limits act immediately, even when a refresh is not due.
    if (inventory_ >= cfg_.max_inventory) cancel_quote(bid_quote_);
    if (inventory_ <= -cfg_.max_inventory) cancel_quote(ask_quote_);

    if (side_paused(OrderSide::BUY)) cancel_quote(bid_quote_);
    if (side_paused(OrderSide::SELL)) cancel_quote(ask_quote_);

    if (!have_mid_ || mid_ <= 0.0) {
        refresh_stats();
        return;
    }

    bool due = false;
    if (!have_quote_mid_) {
        due = true;
    } else {
        const double moved = std::fabs(mid_ - last_quote_mid_);
        if (moved >= cfg_.requote_threshold_ticks * tick_ - kEps) due = true;
    }
    if (now_us_ - last_refresh_us_ >= cfg_.requote_interval_us) due = true;

    // A missing side that is allowed to quote is itself a refresh trigger.
    if (!side_paused(OrderSide::BUY) && inventory_ < cfg_.max_inventory &&
        !bid_quote_.active) {
        due = true;
    }
    if (!side_paused(OrderSide::SELL) && inventory_ > -cfg_.max_inventory &&
        !ask_quote_.active) {
        due = true;
    }

    if (!due) {
        record_inventory();
        refresh_stats();
        return;
    }

    // Cancel before recomputing so the crossing guards see the external book,
    // not the agent's own stale quotes.
    cancel_quote(bid_quote_);
    cancel_quote(ask_quote_);

    const double sigma = std::max(0.0, sigma_);
    const Price r = reservation_price(mid_, inventory_, sigma, cfg_.gamma, cfg_.horizon);

    double spread = optimal_spread(sigma, cfg_.gamma, cfg_.k, cfg_.horizon);
    spread = clamp(spread, cfg_.min_spread_ticks * tick_, cfg_.max_spread_ticks * tick_);

    double widen_bid = 1.0, widen_ask = 1.0;

    const double imbalance = std::fabs(liq_.imbalance);
    if (imbalance > cfg_.imbalance_widen_threshold) {
        const double span = std::max(kEps, 1.0 - cfg_.imbalance_widen_threshold);
        const double excess = clamp((imbalance - cfg_.imbalance_widen_threshold) / span,
                                    0.0, 1.0);
        const double factor = 1.0 + (cfg_.widening_factor - 1.0) * excess;
        widen_bid *= factor;
        widen_ask *= factor;
    }

    if (liq_.depth_near_mid < cfg_.thin_depth_threshold) {
        widen_bid *= cfg_.widening_factor;
        widen_ask *= cfg_.widening_factor;
    }

    if (liq_.bid_void) widen_bid *= cfg_.widening_factor;
    if (liq_.ask_void) widen_ask *= cfg_.widening_factor;

    if (cfg_.spoof_response == SpoofResponse::WIDEN) {
        if (spoof_active_[0]) widen_bid *= cfg_.spoof_widen_factor;
        if (spoof_active_[1]) widen_ask *= cfg_.spoof_widen_factor;
    }

    Price bid_px = floor_to_tick(r - 0.5 * spread * widen_bid, tick_);
    Price ask_px = ceil_to_tick(r + 0.5 * spread * widen_ask, tick_);

    // Never quote a sub-tick spread.
    const double min_spread = cfg_.min_spread_ticks * tick_;
    if (min_spread > 0.0 && ask_px - bid_px < min_spread - kEps) {
        bid_px = floor_to_tick(r - 0.5 * min_spread, tick_);
        ask_px = ceil_to_tick(r + 0.5 * min_spread, tick_);
        if (ask_px - bid_px < min_spread - kEps) {
            ask_px = ceil_to_tick(bid_px + min_spread, tick_);
        }
    }

    // Do not cross the external market.
    const std::optional<Price> ext_bid = book_.best_bid();
    const std::optional<Price> ext_ask = book_.best_ask();
    if (ext_ask && bid_px >= *ext_ask) bid_px = floor_to_tick(*ext_ask - tick_, tick_);
    if (ext_bid && ask_px <= *ext_bid) ask_px = ceil_to_tick(*ext_bid + tick_, tick_);

    // Fat-finger distance from the mark.
    const double max_off = mid_ * cfg_.max_distance_from_mid_pct;
    if (bid_px < mid_ - max_off) bid_px = floor_to_tick(mid_ - max_off, tick_);
    if (ask_px > mid_ + max_off) ask_px = ceil_to_tick(mid_ + max_off, tick_);

    // Self-trade prevention and a final sanity check on the quote pair.
    if (bid_px >= ask_px) ask_px = ceil_to_tick(bid_px + tick_, tick_);

    if (bid_px > 0.0 && !side_paused(OrderSide::BUY)) {
        const Quantity q = desired_size(OrderSide::BUY, bid_px);
        if (q > 0) {
            post_quote(OrderSide::BUY, bid_px, q);
        } else if (inventory_ < cfg_.max_inventory) {
            ++risk_blocks_;
        }
    }

    if (ask_px > 0.0 && !side_paused(OrderSide::SELL)) {
        const Quantity q = desired_size(OrderSide::SELL, ask_px);
        if (q > 0) {
            post_quote(OrderSide::SELL, ask_px, q);
        } else if (inventory_ > -cfg_.max_inventory) {
            ++risk_blocks_;
        }
    }

    last_refresh_us_ = now_us_;
    last_quote_mid_ = mid_;
    have_quote_mid_ = true;
    ++quote_refreshes_;

    record_inventory();
    refresh_stats();
}

void AdaptiveMarketMaker::cancel_quotes() {
    cancel_quote(bid_quote_);
    cancel_quote(ask_quote_);
    refresh_stats();
}

// --- Logging and reporting ------------------------------------------------

void AdaptiveMarketMaker::record_decision(OrderSide side, const std::string& action,
                                          double score, const std::string& detail) {
    if (decisions_.size() >= kMaxDecisions) return;
    decisions_.push_back(MMDecision{now_us_, side, action, score, detail});
}

void AdaptiveMarketMaker::record_inventory() {
    if (inventory_history_.size() >= kMaxInventorySamples) return;
    inventory_history_.push_back(InventorySample{
        now_us_, inventory_, cash_ + static_cast<double>(inventory_) * mark_price()});
}

void AdaptiveMarketMaker::refresh_stats() {
    stats_.participant_id = cfg_.participant_id;
    stats_.now_us = now_us_;
    stats_.killed = killed_;
    stats_.has_bid = bid_quote_.active;
    stats_.has_ask = ask_quote_.active;
    stats_.bid = bid_quote_.active ? bid_quote_.price : 0.0;
    stats_.ask = ask_quote_.active ? ask_quote_.price : 0.0;
    stats_.mid = mark_price();
    stats_.sigma = sigma_;
    stats_.spread = (bid_quote_.active && ask_quote_.active)
                        ? (ask_quote_.price - bid_quote_.price)
                        : 0.0;

    stats_.inventory = inventory_;
    stats_.cash = cash_;
    stats_.realized_pnl = realized_pnl_;
    stats_.unrealized_pnl =
        (inventory_ != 0 && have_mid_)
            ? (static_cast<double>(inventory_) * (mid_ - avg_cost_))
            : 0.0;
    stats_.equity = cash_ + static_cast<double>(inventory_) * mark_price();

    stats_.spread_capture_pnl = spread_capture_pnl_;
    stats_.inventory_pnl = stats_.equity - spread_capture_pnl_;

    stats_.fill_count = fill_count_;
    stats_.filled_qty = filled_qty_;
    stats_.quote_orders = quote_orders_;
    stats_.quote_cancels = quote_cancels_;
    stats_.quote_refreshes = quote_refreshes_;
    stats_.risk_blocks = risk_blocks_;
    stats_.spoof_decisions = decisions_.size();

    stats_.fill_rate =
        posted_qty_ ? static_cast<double>(filled_qty_) / static_cast<double>(posted_qty_)
                    : 0.0;
    stats_.avg_spread_captured =
        filled_qty_ ? spread_capture_pnl_ / static_cast<double>(filled_qty_) : 0.0;
    stats_.order_to_trade_ratio =
        fill_count_ ? static_cast<double>(quote_orders_) / static_cast<double>(fill_count_)
                    : 0.0;

    const uint64_t elapsed_us =
        (clock_started_ && now_us_ >= session_start_us_) ? now_us_ - session_start_us_ : 0;
    stats_.quote_uptime =
        elapsed_us ? static_cast<double>(quoted_us_) / static_cast<double>(elapsed_us) : 0.0;

    stats_.peak_equity = peak_equity_;
    stats_.max_drawdown = max_drawdown_;
    stats_.inventory_samples = inventory_history_.size();
}

std::optional<Price> AdaptiveMarketMaker::bid_price() const {
    if (!bid_quote_.active) return std::nullopt;
    return bid_quote_.price;
}

std::optional<Price> AdaptiveMarketMaker::ask_price() const {
    if (!ask_quote_.active) return std::nullopt;
    return ask_quote_.price;
}

std::string AdaptiveMarketMaker::report() const {
    std::ostringstream os;
    os << std::fixed << std::setprecision(4);

    os << "--- adaptive market maker ---\n";
    os << "  participant      : " << cfg_.participant_id << "\n";
    os << "  killed           : " << (killed_ ? "yes" : "no") << "\n";
    os << "  mid / sigma      : " << mark_price() << " / " << sigma_ << "\n";
    os << "  quotes           : "
       << (bid_quote_.active ? std::to_string(bid_quote_.price) : std::string("-"))
       << " / "
       << (ask_quote_.active ? std::to_string(ask_quote_.price) : std::string("-"))
       << "\n";
    os << "  spread           : " << stats_.spread << "\n";
    os << "  inventory        : " << inventory_ << "   cash: " << cash_ << "\n";
    os << "  equity           : " << stats_.equity << "\n";
    os << "    realized       : " << realized_pnl_ << "\n";
    os << "    unrealized     : " << stats_.unrealized_pnl << "\n";
    os << "    spread capture : " << spread_capture_pnl_ << "\n";
    os << "    inventory PnL  : " << stats_.inventory_pnl << "\n";
    os << "  fills / qty      : " << fill_count_ << " / " << filled_qty_ << "\n";
    os << "  quote orders     : " << quote_orders_
       << "   cancels: " << quote_cancels_
       << "   refreshes: " << quote_refreshes_ << "\n";
    os << "  fill rate        : " << stats_.fill_rate
       << "   avg spread captured: " << stats_.avg_spread_captured << "\n";
    os << "  order / trade    : " << stats_.order_to_trade_ratio << "\n";
    os << "  quote uptime     : " << stats_.quote_uptime << "\n";
    os << "  peak equity      : " << peak_equity_
       << "   max drawdown: " << max_drawdown_ << "\n";
    os << "  risk blocks      : " << risk_blocks_ << "\n";
    os << "  spoof decisions  : " << decisions_.size() << "\n";

    if (!decisions_.empty()) {
        os << "  last decision    : " << decisions_.back().action
           << " on " << side_name(decisions_.back().side)
           << " (" << decisions_.back().detail << ")\n";
    }
    return os.str();
}
