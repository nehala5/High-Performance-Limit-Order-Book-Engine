#pragma once

#include "order.h"
#include "market_data.h"
#include "order_book.h"
#include "json.h"

#include <cstdint>
#include <string>
#include <vector>
#include <optional>

// ============================================================================
// Execution Advisor & Liquidity Regime Classifier
//
// Evaluates market depth (Deep vs Shallow / Thin pools) and provides
// investors & execution traders with:
//   1. Liquidity Regime Classification (DEEP, MODERATE, SHALLOW, ASYMMETRIC)
//   2. Pre-Trade Slippage & Market Impact Simulation (Order Book Walking)
//   3. Actionable Investor Execution Advice (avoiding illiquid traps)
// ============================================================================

enum class LiquidityRegime : uint8_t {
    DEEP = 0,
    MODERATE = 1,
    SHALLOW = 2,
    ASYMMETRIC_BUY_SHALLOW = 3,
    ASYMMETRIC_SELL_SHALLOW = 4,
    DEPLETED = 5
};

const char* liquidity_regime_name(LiquidityRegime regime);

enum class ExecutionRiskLevel : uint8_t {
    LOW = 0,
    MODERATE = 1,
    HIGH = 2,
    CRITICAL = 3
};

const char* execution_risk_name(ExecutionRiskLevel risk);

// Current overall state of the market liquidity
struct LiquidityAssessment {
    LiquidityRegime regime = LiquidityRegime::MODERATE;
    Quantity total_bid_depth = 0;
    Quantity total_ask_depth = 0;
    Quantity depth_near_mid = 0;
    double depth_imbalance = 0.0; // [-1.0, 1.0]
    double spread = 0.0;
    bool bid_void_detected = false;
    bool ask_void_detected = false;
    std::string summary;
    std::string guidance;

    json::Value to_json() const;
};

// Simulated fill breakdown at a single price level
struct ExecutionLevelFill {
    Price price = 0.0;
    Quantity qty_taken = 0;
    Quantity level_remaining = 0;
};

// Simulated pre-trade execution report for a proposed order
struct SlippageEstimate {
    OrderSide side = OrderSide::BUY;
    Quantity requested_qty = 0;
    Quantity filled_qty = 0;
    Quantity remaining_qty = 0;
    bool is_fully_fillable = false;

    Price best_price = 0.0;
    Price worst_price = 0.0;
    Price expected_vwap = 0.0;
    double slippage_pts = 0.0;
    double slippage_ticks = 0.0;
    double slippage_pct = 0.0;

    size_t levels_swept = 0;
    double depth_consumed_pct = 0.0;
    bool void_traversed = false;
    double market_impact_ticks = 0.0;

    ExecutionRiskLevel risk_level = ExecutionRiskLevel::LOW;
    LiquidityRegime regime = LiquidityRegime::DEEP;
    std::string advice;

    std::vector<ExecutionLevelFill> fills;

    json::Value to_json() const;
};

struct AdvisorConfig {
    double shallow_depth_threshold = 300.0;  // depth near mid below this is considered shallow
    double deep_depth_threshold = 2000.0;    // depth near mid above this is considered deep
    double max_safe_spread_ticks = 3.0;      // wider spread indicates potential shallow regime
    double void_gap_ticks = 2.0;             // gap between levels considered a liquidity void
    double tick_size = 0.01;

    // Slippage risk thresholds
    double moderate_slippage_ticks = 2.0;
    double high_slippage_ticks = 5.0;
    double high_consumption_pct = 40.0;      // consuming >40% of available book depth is high risk
};

class ExecutionAdvisor {
public:
    explicit ExecutionAdvisor(AdvisorConfig cfg = {});

    // Assess market liquidity regime from the live book or snapshot
    LiquidityAssessment assess_market(const OrderBook& book) const;
    LiquidityAssessment assess_snapshot(const L2Snapshot& snap) const;

    // Simulate order execution to estimate slippage and market impact
    SlippageEstimate estimate_execution(const OrderBook& book, OrderSide side, Quantity qty) const;
    SlippageEstimate estimate_snapshot(const L2Snapshot& snap, OrderSide side, Quantity qty) const;

    const AdvisorConfig& config() const { return cfg_; }
    void set_config(AdvisorConfig cfg) { cfg_ = cfg; }

private:
    AdvisorConfig cfg_;
};
