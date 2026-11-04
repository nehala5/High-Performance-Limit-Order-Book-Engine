#include "execution_advisor.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

const char* liquidity_regime_name(LiquidityRegime regime) {
    switch (regime) {
        case LiquidityRegime::DEEP:                    return "DEEP";
        case LiquidityRegime::MODERATE:                return "MODERATE";
        case LiquidityRegime::SHALLOW:                 return "SHALLOW";
        case LiquidityRegime::ASYMMETRIC_BUY_SHALLOW:  return "ASYMMETRIC_BUY_SHALLOW";
        case LiquidityRegime::ASYMMETRIC_SELL_SHALLOW: return "ASYMMETRIC_SELL_SHALLOW";
        case LiquidityRegime::DEPLETED:                return "DEPLETED";
    }
    return "UNKNOWN";
}

const char* execution_risk_name(ExecutionRiskLevel risk) {
    switch (risk) {
        case ExecutionRiskLevel::LOW:      return "LOW";
        case ExecutionRiskLevel::MODERATE: return "MODERATE";
        case ExecutionRiskLevel::HIGH:     return "HIGH";
        case ExecutionRiskLevel::CRITICAL: return "CRITICAL";
    }
    return "UNKNOWN";
}

json::Value LiquidityAssessment::to_json() const {
    json::Value v = json::Value::object();
    v.set("regime", liquidity_regime_name(regime));
    v.set("total_bid_depth", static_cast<long long>(total_bid_depth));
    v.set("total_ask_depth", static_cast<long long>(total_ask_depth));
    v.set("depth_near_mid", static_cast<long long>(depth_near_mid));
    v.set("depth_imbalance", depth_imbalance);
    v.set("spread", spread);
    v.set("bid_void_detected", bid_void_detected);
    v.set("ask_void_detected", ask_void_detected);
    v.set("summary", summary);
    v.set("guidance", guidance);
    return v;
}

json::Value SlippageEstimate::to_json() const {
    json::Value v = json::Value::object();
    v.set("side", side == OrderSide::BUY ? "BUY" : "SELL");
    v.set("requested_qty", static_cast<long long>(requested_qty));
    v.set("filled_qty", static_cast<long long>(filled_qty));
    v.set("remaining_qty", static_cast<long long>(remaining_qty));
    v.set("is_fully_fillable", is_fully_fillable);

    v.set("best_price", best_price);
    v.set("worst_price", worst_price);
    v.set("expected_vwap", expected_vwap);
    v.set("slippage_pts", slippage_pts);
    v.set("slippage_ticks", slippage_ticks);
    v.set("slippage_pct", slippage_pct);

    v.set("levels_swept", static_cast<long long>(levels_swept));
    v.set("depth_consumed_pct", depth_consumed_pct);
    v.set("void_traversed", void_traversed);
    v.set("market_impact_ticks", market_impact_ticks);

    v.set("risk_level", execution_risk_name(risk_level));
    v.set("regime", liquidity_regime_name(regime));
    v.set("advice", advice);

    json::Value fills_arr = json::Value::array();
    for (const auto& f : fills) {
        json::Value item = json::Value::object();
        item.set("price", f.price);
        item.set("qty_taken", static_cast<long long>(f.qty_taken));
        item.set("level_remaining", static_cast<long long>(f.level_remaining));
        fills_arr.push(std::move(item));
    }
    v.set("fills", std::move(fills_arr));

    return v;
}

ExecutionAdvisor::ExecutionAdvisor(AdvisorConfig cfg) : cfg_(cfg) {}

LiquidityAssessment ExecutionAdvisor::assess_market(const OrderBook& book) const {
    return assess_snapshot(book.depth(50));
}

LiquidityAssessment ExecutionAdvisor::assess_snapshot(const L2Snapshot& snap) const {
    LiquidityAssessment a;
    a.spread = snap.spread.value_or(0.0);

    for (const auto& l : snap.bids) a.total_bid_depth += l.total_qty;
    for (const auto& l : snap.asks) a.total_ask_depth += l.total_qty;

    // Depth near mid: top 3 levels
    Quantity bid_top3 = 0;
    for (size_t i = 0; i < std::min<size_t>(3, snap.bids.size()); ++i) {
        bid_top3 += snap.bids[i].total_qty;
    }
    Quantity ask_top3 = 0;
    for (size_t i = 0; i < std::min<size_t>(3, snap.asks.size()); ++i) {
        ask_top3 += snap.asks[i].total_qty;
    }
    a.depth_near_mid = bid_top3 + ask_top3;

    if (a.total_bid_depth + a.total_ask_depth > 0) {
        a.depth_imbalance = static_cast<double>(static_cast<int64_t>(a.total_bid_depth) - static_cast<int64_t>(a.total_ask_depth)) /
                            static_cast<double>(a.total_bid_depth + a.total_ask_depth);
    }

    // Detect voids on bid side (bids descending)
    for (size_t i = 0; i + 1 < snap.bids.size(); ++i) {
        double gap = snap.bids[i].price - snap.bids[i + 1].price;
        if (gap > cfg_.void_gap_ticks * cfg_.tick_size + 1e-6) {
            a.bid_void_detected = true;
            break;
        }
    }

    // Detect voids on ask side (asks ascending)
    for (size_t i = 0; i + 1 < snap.asks.size(); ++i) {
        double gap = snap.asks[i + 1].price - snap.asks[i].price;
        if (gap > cfg_.void_gap_ticks * cfg_.tick_size + 1e-6) {
            a.ask_void_detected = true;
            break;
        }
    }

    // Regime classification
    if (snap.bids.empty() || snap.asks.empty()) {
        a.regime = LiquidityRegime::DEPLETED;
        a.summary = "Depleted Market: One or both sides of the order book have zero resting liquidity.";
        a.guidance = "DO NOT place aggressive market orders. There is insufficient liquidity to support execution.";
        return a;
    }

    double max_safe_spread = cfg_.max_safe_spread_ticks * cfg_.tick_size;

    if (bid_top3 < cfg_.shallow_depth_threshold && ask_top3 >= cfg_.deep_depth_threshold / 2) {
        a.regime = LiquidityRegime::ASYMMETRIC_SELL_SHALLOW;
        a.summary = "Asymmetric Liquidity: Sell-side (bids) is shallow while buy-side is well-supported.";
        a.guidance = "Sellers face high downward slippage. If selling, use resting LIMIT orders; avoid large market sells.";
    } else if (ask_top3 < cfg_.shallow_depth_threshold && bid_top3 >= cfg_.deep_depth_threshold / 2) {
        a.regime = LiquidityRegime::ASYMMETRIC_BUY_SHALLOW;
        a.summary = "Asymmetric Liquidity: Buy-side (asks) is shallow while bids are well-supported.";
        a.guidance = "Buyers face high upward slippage. If buying, use resting LIMIT orders; avoid aggressive market buys.";
    } else if (a.depth_near_mid < cfg_.shallow_depth_threshold || a.spread > max_safe_spread ||
               (a.bid_void_detected && a.ask_void_detected)) {
        a.regime = LiquidityRegime::SHALLOW;
        a.summary = "Shallow / Thin Market: Very low resting depth near the touch with wide spreads or liquidity voids.";
        a.guidance = "High Market Impact Zone: A single moderate-to-large order will destabilize the book ('tipsy-topsy'). Recommend waiting for depth replenishment or slicing orders into micro-lots.";
    } else if (a.depth_near_mid >= cfg_.deep_depth_threshold && a.spread <= max_safe_spread &&
               !a.bid_void_detected && !a.ask_void_detected) {
        a.regime = LiquidityRegime::DEEP;
        a.summary = "Deep Liquidity Pool: Thick resting volume on both sides with tight spread and high absorption capacity.";
        a.guidance = "Optimal Execution Zone: Orders can be executed cleanly with minimal price slippage and low market impact.";
    } else {
        a.regime = LiquidityRegime::MODERATE;
        a.summary = "Moderate Liquidity: Standard order book depth with normal market conditions.";
        a.guidance = "Standard Execution: Market orders under normal size will execute with expected baseline slippage.";
    }

    return a;
}

SlippageEstimate ExecutionAdvisor::estimate_execution(const OrderBook& book, OrderSide side, Quantity qty) const {
    return estimate_snapshot(book.depth(100), side, qty);
}

SlippageEstimate ExecutionAdvisor::estimate_snapshot(const L2Snapshot& snap, OrderSide side, Quantity qty) const {
    SlippageEstimate est;
    est.side = side;
    est.requested_qty = qty;

    const std::vector<PriceLevel>& levels = (side == OrderSide::BUY ? snap.asks : snap.bids);
    Quantity total_side_depth = 0;
    for (const auto& l : levels) total_side_depth += l.total_qty;

    if (levels.empty() || qty == 0) {
        est.is_fully_fillable = false;
        est.remaining_qty = qty;
        est.risk_level = ExecutionRiskLevel::CRITICAL;
        est.regime = LiquidityRegime::DEPLETED;
        est.advice = "Critical Error: No resting liquidity available on the target side. Execution impossible.";
        return est;
    }

    est.best_price = levels.front().price;
    Quantity remaining = qty;
    double total_notional = 0.0;
    double prev_level_price = est.best_price;

    for (size_t i = 0; i < levels.size() && remaining > 0; ++i) {
        const auto& lvl = levels[i];

        // Check for gap / void jump
        if (i > 0) {
            double gap = std::abs(lvl.price - prev_level_price);
            if (gap > cfg_.void_gap_ticks * cfg_.tick_size + 1e-6) {
                est.void_traversed = true;
            }
        }
        prev_level_price = lvl.price;

        Quantity fill = std::min(remaining, lvl.total_qty);
        total_notional += static_cast<double>(fill) * lvl.price;
        remaining -= fill;
        est.filled_qty += fill;
        est.levels_swept++;
        est.worst_price = lvl.price;

        ExecutionLevelFill lf;
        lf.price = lvl.price;
        lf.qty_taken = fill;
        lf.level_remaining = (lvl.total_qty >= fill ? lvl.total_qty - fill : 0);
        est.fills.push_back(lf);
    }

    est.remaining_qty = remaining;
    est.is_fully_fillable = (remaining == 0);

    if (est.filled_qty > 0) {
        est.expected_vwap = total_notional / static_cast<double>(est.filled_qty);
        est.slippage_pts = std::abs(est.expected_vwap - est.best_price);
        est.slippage_ticks = est.slippage_pts / cfg_.tick_size;
        est.slippage_pct = (est.slippage_pts / est.best_price) * 100.0;
        est.market_impact_ticks = std::abs(est.worst_price - est.best_price) / cfg_.tick_size;
    }

    if (total_side_depth > 0) {
        est.depth_consumed_pct = (static_cast<double>(est.filled_qty) / static_cast<double>(total_side_depth)) * 100.0;
    }

    // Determine liquidity regime from assessment
    LiquidityAssessment assessment = assess_snapshot(snap);
    est.regime = assessment.regime;

    // Determine Execution Risk Level
    if (!est.is_fully_fillable) {
        est.risk_level = ExecutionRiskLevel::CRITICAL;
    } else if (est.slippage_ticks >= cfg_.high_slippage_ticks ||
               est.depth_consumed_pct >= cfg_.high_consumption_pct ||
               est.void_traversed ||
               est.levels_swept >= 5) {
        est.risk_level = ExecutionRiskLevel::HIGH;
    } else if (est.slippage_ticks >= cfg_.moderate_slippage_ticks ||
               est.levels_swept >= 2 ||
               est.depth_consumed_pct >= 20.0) {
        est.risk_level = ExecutionRiskLevel::MODERATE;
    } else {
        est.risk_level = ExecutionRiskLevel::LOW;
    }

    // Formulate tailored advice
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);

    if (est.risk_level == ExecutionRiskLevel::LOW) {
        ss << "SAFE EXECUTION: Market is deep. Expected slippage is minimal ("
           << est.slippage_ticks << " ticks / " << est.slippage_pct << "%). "
           << "Order sweeps " << est.levels_swept << " level(s) taking "
           << est.depth_consumed_pct << "% of depth. Direct execution is recommended.";
    } else if (est.risk_level == ExecutionRiskLevel::MODERATE) {
        ss << "MODERATE SLIPPAGE (" << est.slippage_ticks << " ticks): "
           << "Order will sweep " << est.levels_swept << " price levels from "
           << est.best_price << " to " << est.worst_price << " (VWAP " << est.expected_vwap << "). "
           << "Recommendation: Place a passive LIMIT order near the touch to capture the spread rather than paying market slippage.";
    } else if (est.risk_level == ExecutionRiskLevel::HIGH) {
        ss << "HIGH SLIPPAGE WARNING (SHALLOW ZONE): Executing " << qty << " units will sweep "
           << est.levels_swept << " price levels up to " << est.worst_price << ", consuming "
           << est.depth_consumed_pct << "% of available depth with " << est.slippage_ticks << " ticks of slippage ("
           << est.slippage_pct << "%). ";
        if (est.void_traversed) {
            ss << "Order will traverse empty price voids! ";
        }
        ss << "Recommendation: DO NOT submit a single market order. Split into smaller algorithmic slices (TWAP/VWAP) or use iceberg limit orders to avoid moving the market against yourself.";
    } else { // CRITICAL
        ss << "CRITICAL DEPLETION WARNING: The book cannot fully absorb this order! Only "
           << est.filled_qty << " of " << qty << " units are available. "
           << "Executing this as a market order will completely drain the book and disrupt the market. "
           << "Recommendation: Scale down order quantity or wait for liquidity to replenish.";
    }

    est.advice = ss.str();
    return est;
}
