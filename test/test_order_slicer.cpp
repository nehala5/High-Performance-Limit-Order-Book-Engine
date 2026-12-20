#include "order_slicer.hpp"

#include <iostream>
#include <cassert>

static int failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::cerr << "FAIL: " << #cond << " @line " << __LINE__ << "\n"; \
        ++failures; \
    } \
} while (0)

void test_iceberg_slicing() {
    OrderSlicer slicer;

    ParentOrder p;
    p.symbol = "AAPL";
    p.side = OrderSide::BUY;
    p.total_qty = 300;
    p.slice_qty = 100;
    p.limit_price = 150.00;
    p.strategy = SliceStrategy::ICEBERG;

    uint64_t pid = slicer.submit_parent(p);
    CHECK(pid > 0);

    LiquidityAssessment liq;
    liq.regime = LiquidityRegime::DEEP;

    // Tick 1: should emit 1st slice of 100
    auto actions1 = slicer.on_timer(1000, liq);
    CHECK(actions1.size() == 1);
    CHECK(actions1[0].qty == 100);
    CHECK(actions1[0].price == 150.00);
    OrderId cid1 = actions1[0].child_id;

    // Tick 2: child 1 still working, should emit 0
    auto actions2 = slicer.on_timer(2000, liq);
    CHECK(actions2.empty());

    // Fill child 1
    slicer.on_fill(cid1, 100, 150.00);
    const ParentOrder* check1 = slicer.get_parent(pid);
    CHECK(check1->filled_qty == 100);
    CHECK(check1->working_qty == 0);

    // Tick 3: should emit 2nd slice of 100
    auto actions3 = slicer.on_timer(3000, liq);
    CHECK(actions3.size() == 1);
    CHECK(actions3[0].qty == 100);
    OrderId cid2 = actions3[0].child_id;

    // Fill child 2
    slicer.on_fill(cid2, 100, 150.00);

    // Tick 4: should emit final 3rd slice of 100
    auto actions4 = slicer.on_timer(4000, liq);
    CHECK(actions4.size() == 1);
    CHECK(actions4[0].qty == 100);
    OrderId cid3 = actions4[0].child_id;

    // Fill child 3
    slicer.on_fill(cid3, 100, 150.00);

    // Parent should be COMPLETED!
    const ParentOrder* final_p = slicer.get_parent(pid);
    CHECK(final_p->is_done());
    CHECK(final_p->status == ParentOrderStatus::COMPLETED);
    CHECK(final_p->filled_qty == 300);
}

void test_twap_slicing() {
    OrderSlicer slicer;

    ParentOrder p;
    p.symbol = "TSLA";
    p.side = OrderSide::SELL;
    p.total_qty = 200;
    p.slice_qty = 100;
    p.interval_us = 1000;
    p.strategy = SliceStrategy::TWAP;

    uint64_t pid = slicer.submit_parent(p);

    LiquidityAssessment liq;
    liq.regime = LiquidityRegime::MODERATE;

    // t = 1000: emits slice 1
    auto a1 = slicer.on_timer(1000, liq);
    CHECK(a1.size() == 1);
    CHECK(a1[0].qty == 100);

    // t = 1500 (only 500us elapsed < 1000us interval): emits 0
    auto a2 = slicer.on_timer(1500, liq);
    CHECK(a2.empty());

    // t = 2000 (1000us elapsed): emits slice 2
    auto a3 = slicer.on_timer(2000, liq);
    CHECK(a3.size() == 1);
    CHECK(a3[0].qty == 100);
}

void test_adaptive_depth_slicing() {
    OrderSlicer slicer;

    ParentOrder p;
    p.symbol = "MSFT";
    p.side = OrderSide::BUY;
    p.total_qty = 1000;
    p.slice_qty = 200;
    p.strategy = SliceStrategy::ADAPTIVE_DEPTH;

    uint64_t pid = slicer.submit_parent(p);

    // 1. In Shallow regime: Slicer must NOT emit slices to avoid moving the thin market
    LiquidityAssessment shallow_liq;
    shallow_liq.regime = LiquidityRegime::SHALLOW;
    auto a_shallow = slicer.on_timer(1000, shallow_liq);
    CHECK(a_shallow.empty());

    // 2. In Deep regime (depth near mid = 5000): emits safe slice
    LiquidityAssessment deep_liq;
    deep_liq.regime = LiquidityRegime::DEEP;
    deep_liq.depth_near_mid = 5000;
    auto a_deep = slicer.on_timer(2000, deep_liq);
    CHECK(a_deep.size() == 1);
    CHECK(a_deep[0].qty <= 200);
}

void test_parent_cancellation() {
    OrderSlicer slicer;

    ParentOrder p;
    p.total_qty = 500;
    p.slice_qty = 100;
    p.strategy = SliceStrategy::TWAP;
    p.interval_us = 1000;

    uint64_t pid = slicer.submit_parent(p);
    LiquidityAssessment liq;
    liq.regime = LiquidityRegime::DEEP;

    auto a1 = slicer.on_timer(1000, liq);
    CHECK(a1.size() == 1);

    std::vector<ChildOrderAction> cancel_actions;
    bool ok = slicer.cancel_parent(pid, cancel_actions);
    CHECK(ok);
    CHECK(cancel_actions.size() == 1);
    CHECK(cancel_actions[0].action == ChildActionType::CANCEL);

    const ParentOrder* p_cancelled = slicer.get_parent(pid);
    CHECK(p_cancelled->status == ParentOrderStatus::CANCELLED);
}

void test_pov_and_vwap_slicing() {
    // POV scales child slice to recorded market volume
    {
        OrderSlicer slicer;
        ParentOrder p;
        p.strategy = SliceStrategy::POV;
        p.side = OrderSide::BUY;
        p.total_qty = 1000;
        p.slice_qty = 300;
        p.pov_rate = 0.20;
        p.interval_us = 1000;
        slicer.submit_parent(p);

        LiquidityAssessment liq;
        liq.regime = LiquidityRegime::DEEP;
        slicer.record_market_volume(1000); // 20% of 1000 = 200
        auto a1 = slicer.on_timer(1000, liq);
        CHECK(a1.size() == 1);
        CHECK(a1[0].qty == 200);
    }

    // VWAP emits U-shaped weighted slices (larger at start/end, smaller in middle)
    {
        OrderSlicer slicer;
        ParentOrder p;
        p.strategy = SliceStrategy::VWAP;
        p.side = OrderSide::SELL;
        p.total_qty = 1000;
        p.slice_qty = 100;
        p.vwap_buckets = 4;
        p.interval_us = 1000;
        slicer.submit_parent(p);

        LiquidityAssessment liq;
        liq.regime = LiquidityRegime::DEEP;
        auto a0 = slicer.on_timer(1000, liq); // bucket 0: norm=1.0 -> weight=1.5 -> 150
        auto a1 = slicer.on_timer(2000, liq); // bucket 1: norm=0.33 -> weight=1.0 -> 100
        CHECK(a0.size() == 1 && a1.size() == 1);
        CHECK(a0[0].qty > a1[0].qty);
    }
}

int main() {
    std::cout << "Running Order Slicer unit tests...\n";

    test_iceberg_slicing();
    test_twap_slicing();
    test_adaptive_depth_slicing();
    test_parent_cancellation();
    test_pov_and_vwap_slicing();

    if (failures == 0) {
        std::cout << "All Order Slicer tests passed successfully!\n";
        return 0;
    } else {
        std::cerr << failures << " test failure(s) detected.\n";
        return 1;
    }
}
