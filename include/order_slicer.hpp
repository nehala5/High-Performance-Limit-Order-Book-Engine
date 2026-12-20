#pragma once

#include "order.h"
#include "execution_advisor.hpp"
#include "json.h"

#include <cstdint>
#include <string>
#include <vector>
#include <unordered_map>
#include <optional>

// ============================================================================
// Smart Order Slicer (TWAP / Iceberg / Adaptive Algorithmic Execution)
//
// Automatically decomposes large institutional parent orders into optimal
// child slices, preventing market disruption in shallow liquidity pools.
// ============================================================================

enum class SliceStrategy : uint8_t {
    ICEBERG = 0,         // Shows a small visible peak, replenishing on fill
    TWAP = 1,            // Time-Weighted Average Price (evenly spaced slices)
    ADAPTIVE_DEPTH = 2,  // Dynamically scales slice size to available book depth
    POV = 3,             // Percentage of Volume (scales to recent tape volume)
    VWAP = 4             // Volume-Weighted Average Price (U-shaped bucket schedule)
};

const char* slice_strategy_name(SliceStrategy s);

enum class ParentOrderStatus : uint8_t {
    ACTIVE = 0,
    PAUSED = 1,
    COMPLETED = 2,
    CANCELLED = 3
};

const char* parent_order_status_name(ParentOrderStatus s);

enum class ChildActionType : uint8_t {
    ADD_LIMIT = 0,
    ADD_MARKET = 1,
    CANCEL = 2
};

struct ChildOrderAction {
    ChildActionType action = ChildActionType::ADD_LIMIT;
    uint64_t parent_id = 0;
    OrderId child_id = 0;
    OrderSide side = OrderSide::BUY;
    Price price = 0.0;
    Quantity qty = 0;
};

struct ParentOrder {
    uint64_t id = 0;
    std::string symbol = "LOB";
    OrderSide side = OrderSide::BUY;
    Quantity total_qty = 0;
    Quantity filled_qty = 0;
    Quantity working_qty = 0;
    Price limit_price = 0.0; // 0.0 means unconstrained
    SliceStrategy strategy = SliceStrategy::ICEBERG;

    Quantity slice_qty = 50; // visible display qty or slice size
    uint64_t interval_us = 1000000; // 1s default interval for TWAP
    uint64_t last_action_us = 0;
    double   pov_rate = 0.15;       // POV target participation rate (15% default)
    uint64_t vwap_buckets = 6;      // VWAP schedule bucket count
    uint64_t vwap_step = 0;         // current VWAP bucket index
    ParentOrderStatus status = ParentOrderStatus::ACTIVE;

    double avg_fill_price = 0.0;
    double benchmark_touch_price = 0.0;
    double total_notional = 0.0;

    std::unordered_map<OrderId, Quantity> active_children; // child_id -> working_qty

    Quantity remaining_qty() const {
        return total_qty >= filled_qty ? total_qty - filled_qty : 0;
    }

    bool is_done() const {
        return filled_qty >= total_qty;
    }

    json::Value to_json() const;
};

class OrderSlicer {
public:
    explicit OrderSlicer(uint64_t next_child_id_start = 800000ULL);

    // Submit a new parent order to slice
    uint64_t submit_parent(ParentOrder order);

    // Periodic evaluation loop: inspects market liquidity and returns actions to take
    std::vector<ChildOrderAction> on_timer(uint64_t now_us, const LiquidityAssessment& liq);

    // Record observed tape volume for POV participation sizing
    void record_market_volume(Quantity vol) { market_volume_window_ += vol; }

    // Account for executions of child orders
    void on_fill(OrderId child_id, Quantity filled_qty, Price fill_price);

    // Account for termination (cancelled/filled/rejected) of child orders
    void on_child_closed(OrderId child_id);

    bool pause_parent(uint64_t parent_id);
    bool resume_parent(uint64_t parent_id);
    bool cancel_parent(uint64_t parent_id, std::vector<ChildOrderAction>& cancel_actions);

    const ParentOrder* get_parent(uint64_t parent_id) const;
    std::vector<ParentOrder> all_orders() const;

    json::Value to_json() const;

private:
    uint64_t next_parent_id_ = 1;
    uint64_t next_child_id_ = 800000ULL;
    Quantity market_volume_window_ = 0;
    std::unordered_map<uint64_t, ParentOrder> parents_;
    std::unordered_map<OrderId, uint64_t> child_to_parent_; // child_id -> parent_id

    OrderId allocate_child_id();
    void emit_child_slice(ParentOrder& p, Quantity slice, uint64_t now_us,
                          std::vector<ChildOrderAction>& actions);
};
