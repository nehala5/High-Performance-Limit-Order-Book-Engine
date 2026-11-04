#include "execution_advisor.hpp"

#include <iostream>
#include <cassert>
#include <cmath>

static int failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::cerr << "FAIL: " << #cond << " @line " << __LINE__ << "\n"; \
        ++failures; \
    } \
} while (0)

#define CHECK_NEAR(a, b, eps) do { \
    if (std::abs((a) - (b)) > (eps)) { \
        std::cerr << "FAIL: " << #a << " (" << (a) << ") != " << #b << " (" << (b) << ") @line " << __LINE__ << "\n"; \
        ++failures; \
    } \
} while (0)

void test_deep_vs_shallow_assessment() {
    ExecutionAdvisor advisor;

    // 1. Deep Book
    L2Snapshot deep_snap;
    deep_snap.best_bid = 100.00;
    deep_snap.best_ask = 100.01;
    deep_snap.spread = 0.01;
    deep_snap.mid_price = 100.005;

    deep_snap.bids = {
        {100.00, 1500, 10},
        {99.99, 2000, 15},
        {99.98, 2500, 20}
    };
    deep_snap.asks = {
        {100.01, 1500, 10},
        {100.02, 2000, 15},
        {100.03, 2500, 20}
    };

    LiquidityAssessment deep_res = advisor.assess_snapshot(deep_snap);
    CHECK(deep_res.regime == LiquidityRegime::DEEP);
    CHECK(!deep_res.bid_void_detected);
    CHECK(!deep_res.ask_void_detected);
    CHECK(deep_res.depth_near_mid >= 2000);

    // 2. Shallow Book (low depth near mid and void)
    L2Snapshot shallow_snap;
    shallow_snap.best_bid = 100.00;
    shallow_snap.best_ask = 100.05; // 5 ticks wide spread
    shallow_snap.spread = 0.05;
    shallow_snap.bids = {
        {100.00, 25, 1},
        {99.90, 40, 1} // 10 tick gap -> Void!
    };
    shallow_snap.asks = {
        {100.05, 30, 1},
        {100.20, 50, 1} // 15 tick gap -> Void!
    };

    LiquidityAssessment shallow_res = advisor.assess_snapshot(shallow_snap);
    CHECK(shallow_res.regime == LiquidityRegime::SHALLOW);
    CHECK(shallow_res.bid_void_detected);
    CHECK(shallow_res.ask_void_detected);
    CHECK(shallow_res.summary.find("Shallow") != std::string::npos);
}

void test_asymmetric_liquidity() {
    ExecutionAdvisor advisor;

    L2Snapshot snap;
    snap.best_bid = 50.00;
    snap.best_ask = 50.01;
    snap.spread = 0.01;

    // Very deep bids
    snap.bids = {
        {50.00, 3000, 20},
        {49.99, 4000, 25}
    };
    // Shallow asks
    snap.asks = {
        {50.01, 50, 1},
        {50.02, 60, 1}
    };

    LiquidityAssessment res = advisor.assess_snapshot(snap);
    CHECK(res.regime == LiquidityRegime::ASYMMETRIC_BUY_SHALLOW);
    CHECK(res.guidance.find("Buyers face high upward slippage") != std::string::npos);
}

void test_slippage_clean_execution() {
    ExecutionAdvisor advisor;

    L2Snapshot snap;
    snap.best_bid = 100.00;
    snap.best_ask = 100.01;
    snap.asks = {
        {100.01, 1000, 5},
        {100.02, 1000, 5}
    };

    // Buy 200 units (less than 1st level size 1000)
    SlippageEstimate est = advisor.estimate_snapshot(snap, OrderSide::BUY, 200);
    CHECK(est.is_fully_fillable);
    CHECK(est.filled_qty == 200);
    CHECK(est.levels_swept == 1);
    CHECK_NEAR(est.expected_vwap, 100.01, 1e-6);
    CHECK_NEAR(est.slippage_ticks, 0.0, 1e-6);
    CHECK(est.risk_level == ExecutionRiskLevel::LOW);
    CHECK(est.advice.find("SAFE EXECUTION") != std::string::npos);
}

void test_slippage_sweeping_shallow_book() {
    ExecutionAdvisor advisor;

    L2Snapshot snap;
    snap.best_bid = 100.00;
    snap.best_ask = 100.01;
    snap.asks = {
        {100.01, 100, 1},
        {100.03, 100, 1}, // 2 tick gap (void!)
        {100.05, 100, 1},
        {100.10, 200, 1}  // 5 tick gap
    };

    // Buy 350 units: sweeps levels 1, 2, 3, and part of 4
    SlippageEstimate est = advisor.estimate_snapshot(snap, OrderSide::BUY, 350);
    CHECK(est.is_fully_fillable);
    CHECK(est.filled_qty == 350);
    CHECK(est.levels_swept == 4);
    CHECK(est.best_price == 100.01);
    CHECK(est.worst_price == 100.10);
    CHECK(est.void_traversed);

    // Expected VWAP:
    // 100 * 100.01 = 10001
    // 100 * 100.03 = 10003
    // 100 * 100.05 = 10005
    //  50 * 100.10 =  5005
    // Sum = 35014 / 350 = 100.04
    CHECK_NEAR(est.expected_vwap, 100.04, 1e-6);
    CHECK_NEAR(est.slippage_pts, 0.03, 1e-6);
    CHECK_NEAR(est.slippage_ticks, 3.0, 1e-6);

    CHECK(est.risk_level == ExecutionRiskLevel::HIGH);
    CHECK(est.advice.find("HIGH SLIPPAGE WARNING") != std::string::npos);
}

void test_slippage_depleted_book() {
    ExecutionAdvisor advisor;

    L2Snapshot snap;
    snap.best_bid = 100.00;
    snap.best_ask = 100.01;
    snap.asks = {
        {100.01, 50, 1}
    };

    // Try to buy 500 when only 50 available!
    SlippageEstimate est = advisor.estimate_snapshot(snap, OrderSide::BUY, 500);
    CHECK(!est.is_fully_fillable);
    CHECK(est.filled_qty == 50);
    CHECK(est.remaining_qty == 450);
    CHECK(est.risk_level == ExecutionRiskLevel::CRITICAL);
    CHECK(est.advice.find("CRITICAL DEPLETION WARNING") != std::string::npos);
}

void test_json_output() {
    ExecutionAdvisor advisor;
    L2Snapshot snap;
    snap.best_bid = 100.00;
    snap.best_ask = 100.01;
    snap.asks = {{100.01, 100, 1}};
    snap.bids = {{100.00, 100, 1}};

    LiquidityAssessment a = advisor.assess_snapshot(snap);
    std::string json_a = json::dump(a.to_json());
    CHECK(json_a.find("\"regime\":") != std::string::npos);

    SlippageEstimate est = advisor.estimate_snapshot(snap, OrderSide::BUY, 50);
    std::string json_est = json::dump(est.to_json());
    CHECK(json_est.find("\"slippage_ticks\":") != std::string::npos);
    CHECK(json_est.find("\"risk_level\":") != std::string::npos);
}

int main() {
    std::cout << "Running Execution Advisor unit tests...\n";

    test_deep_vs_shallow_assessment();
    test_asymmetric_liquidity();
    test_slippage_clean_execution();
    test_slippage_sweeping_shallow_book();
    test_slippage_depleted_book();
    test_json_output();

    if (failures == 0) {
        std::cout << "All Execution Advisor tests passed successfully!\n";
        return 0;
    } else {
        std::cerr << failures << " test failure(s) detected.\n";
        return 1;
    }
}
