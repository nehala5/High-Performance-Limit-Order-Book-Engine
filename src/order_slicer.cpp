#include "order_slicer.hpp"

#include <algorithm>

const char* slice_strategy_name(SliceStrategy s) {
    switch (s) {
        case SliceStrategy::ICEBERG:        return "ICEBERG";
        case SliceStrategy::TWAP:           return "TWAP";
        case SliceStrategy::ADAPTIVE_DEPTH: return "ADAPTIVE_DEPTH";
        case SliceStrategy::POV:            return "POV";
        case SliceStrategy::VWAP:           return "VWAP";
    }
    return "UNKNOWN";
}

const char* parent_order_status_name(ParentOrderStatus s) {
    switch (s) {
        case ParentOrderStatus::ACTIVE:    return "ACTIVE";
        case ParentOrderStatus::PAUSED:    return "PAUSED";
        case ParentOrderStatus::COMPLETED: return "COMPLETED";
        case ParentOrderStatus::CANCELLED: return "CANCELLED";
    }
    return "UNKNOWN";
}

json::Value ParentOrder::to_json() const {
    json::Value v = json::Value::object();
    v.set("id", static_cast<long long>(id));
    v.set("symbol", symbol);
    v.set("side", side == OrderSide::BUY ? "BUY" : "SELL");
    v.set("total_qty", static_cast<long long>(total_qty));
    v.set("filled_qty", static_cast<long long>(filled_qty));
    v.set("remaining_qty", static_cast<long long>(remaining_qty()));
    v.set("working_qty", static_cast<long long>(working_qty));
    v.set("limit_price", limit_price);
    v.set("strategy", slice_strategy_name(strategy));
    v.set("slice_qty", static_cast<long long>(slice_qty));
    v.set("status", parent_order_status_name(status));
    v.set("avg_fill_price", avg_fill_price);
    v.set("benchmark_touch_price", benchmark_touch_price);
    v.set("active_children_count", static_cast<long long>(active_children.size()));
    return v;
}

OrderSlicer::OrderSlicer(uint64_t next_child_id_start)
    : next_child_id_(next_child_id_start) {}

OrderId OrderSlicer::allocate_child_id() {
    return static_cast<OrderId>(next_child_id_++);
}

void OrderSlicer::emit_child_slice(ParentOrder& p, Quantity slice, uint64_t now_us,
                                   std::vector<ChildOrderAction>& actions) {
    if (slice == 0) return;
    OrderId cid = allocate_child_id();
    ChildOrderAction a;
    a.action = (p.limit_price > 0.0 ? ChildActionType::ADD_LIMIT : ChildActionType::ADD_MARKET);
    a.parent_id = p.id;
    a.child_id = cid;
    a.side = p.side;
    a.price = p.limit_price;
    a.qty = slice;
    actions.push_back(a);

    p.active_children[cid] = slice;
    p.working_qty += slice;
    p.last_action_us = now_us;
    child_to_parent_[cid] = p.id;
}

uint64_t OrderSlicer::submit_parent(ParentOrder order) {
    if (order.id == 0) {
        order.id = next_parent_id_++;
    }
    order.status = ParentOrderStatus::ACTIVE;
    order.last_action_us = 0;
    uint64_t id = order.id;
    parents_[id] = std::move(order);
    return id;
}

std::vector<ChildOrderAction> OrderSlicer::on_timer(uint64_t now_us, const LiquidityAssessment& liq) {
    std::vector<ChildOrderAction> actions;

    for (auto& kv : parents_) {
        ParentOrder& p = kv.second;
        if (p.status != ParentOrderStatus::ACTIVE) continue;

        if (p.is_done()) {
            p.status = ParentOrderStatus::COMPLETED;
            continue;
        }

        Quantity unallocated = 0;
        if (p.total_qty > p.filled_qty + p.working_qty) {
            unallocated = p.total_qty - (p.filled_qty + p.working_qty);
        }
        if (unallocated == 0) continue;

        // 1. Iceberg Strategy: Post next slice only when previous child slice is filled
        if (p.strategy == SliceStrategy::ICEBERG) {
            if (p.active_children.empty()) {
                emit_child_slice(p, std::min(p.slice_qty, unallocated), now_us, actions);
            }
        }
        // 2. TWAP Strategy: Emit child slice every interval_us
        else if (p.strategy == SliceStrategy::TWAP) {
            if (p.last_action_us == 0 || now_us - p.last_action_us >= p.interval_us) {
                emit_child_slice(p, std::min(p.slice_qty, unallocated), now_us, actions);
            }
        }
        // 3. Adaptive Depth Strategy: Check liquidity regime!
        else if (p.strategy == SliceStrategy::ADAPTIVE_DEPTH) {
            // If the market is SHALLOW or DEPLETED on target side, PAUSE or back off!
            bool is_shallow = (liq.regime == LiquidityRegime::SHALLOW ||
                               liq.regime == LiquidityRegime::DEPLETED);
            if (p.side == OrderSide::BUY && liq.regime == LiquidityRegime::ASYMMETRIC_BUY_SHALLOW) {
                is_shallow = true;
            }
            if (p.side == OrderSide::SELL && liq.regime == LiquidityRegime::ASYMMETRIC_SELL_SHALLOW) {
                is_shallow = true;
            }

            if (is_shallow) {
                // In a shallow book, do not cross or sweep; back off until liquidity replenishes
                continue;
            }

            // In deep/moderate book, scale child order to at most 10% of near-mid depth
            if (p.last_action_us == 0 || now_us - p.last_action_us >= p.interval_us) {
                Quantity safe_slice = std::max<Quantity>(10, liq.depth_near_mid / 10);
                safe_slice = std::min(safe_slice, p.slice_qty);
                safe_slice = std::min(safe_slice, unallocated);
                emit_child_slice(p, safe_slice, now_us, actions);
            }
        }
        // 4. POV (Percentage of Volume): Scale child slice to observed tape volume
        else if (p.strategy == SliceStrategy::POV) {
            if (p.last_action_us == 0 || now_us - p.last_action_us >= p.interval_us) {
                double rate = std::clamp(p.pov_rate, 0.01, 0.50);
                Quantity target = (market_volume_window_ > 0)
                    ? std::max<Quantity>(1, static_cast<Quantity>(market_volume_window_ * rate))
                    : std::min<Quantity>(p.slice_qty, std::max<Quantity>(10, p.total_qty / 10));
                Quantity slice = std::min({target, p.slice_qty, unallocated});
                emit_child_slice(p, slice, now_us, actions);
            }
        }
        // 5. VWAP (Volume-Weighted Average Price): U-shaped intraday bucket schedule
        else if (p.strategy == SliceStrategy::VWAP) {
            if (p.last_action_us == 0 || now_us - p.last_action_us >= p.interval_us) {
                uint64_t buckets = std::max<uint64_t>(2, p.vwap_buckets);
                uint64_t step = p.vwap_step % buckets;
                // U-shaped weight: higher at open/close (1.5x), lighter in mid-session (0.75x)
                double norm = (buckets > 1)
                    ? std::abs(2.0 * static_cast<double>(step) / static_cast<double>(buckets - 1) - 1.0)
                    : 1.0;
                double weight = 0.75 + 0.75 * norm;
                Quantity weighted = std::max<Quantity>(1, static_cast<Quantity>(p.slice_qty * weight));
                Quantity slice = std::min(weighted, unallocated);
                emit_child_slice(p, slice, now_us, actions);
                ++p.vwap_step;
            }
        }
    }

    market_volume_window_ = 0;
    return actions;
}

void OrderSlicer::on_fill(OrderId child_id, Quantity filled_qty, Price fill_price) {
    auto it = child_to_parent_.find(child_id);
    if (it == child_to_parent_.end()) return;
    uint64_t pid = it->second;

    auto pit = parents_.find(pid);
    if (pit == parents_.end()) return;
    ParentOrder& p = pit->second;

    p.filled_qty += filled_qty;
    p.total_notional += static_cast<double>(filled_qty) * fill_price;
    if (p.filled_qty > 0) {
        p.avg_fill_price = p.total_notional / static_cast<double>(p.filled_qty);
    }

    if (p.working_qty >= filled_qty) {
        p.working_qty -= filled_qty;
    } else {
        p.working_qty = 0;
    }

    auto cit = p.active_children.find(child_id);
    if (cit != p.active_children.end()) {
        if (cit->second <= filled_qty) {
            p.active_children.erase(cit);
            child_to_parent_.erase(child_id);
        } else {
            cit->second -= filled_qty;
        }
    }

    if (p.is_done()) {
        p.status = ParentOrderStatus::COMPLETED;
    }
}

void OrderSlicer::on_child_closed(OrderId child_id) {
    auto it = child_to_parent_.find(child_id);
    if (it == child_to_parent_.end()) return;
    uint64_t pid = it->second;
    child_to_parent_.erase(it);

    auto pit = parents_.find(pid);
    if (pit == parents_.end()) return;
    ParentOrder& p = pit->second;

    auto cit = p.active_children.find(child_id);
    if (cit != p.active_children.end()) {
        Quantity rem = cit->second;
        if (p.working_qty >= rem) p.working_qty -= rem;
        else p.working_qty = 0;
        p.active_children.erase(cit);
    }
}

bool OrderSlicer::pause_parent(uint64_t parent_id) {
    auto it = parents_.find(parent_id);
    if (it == parents_.end()) return false;
    if (it->second.status == ParentOrderStatus::ACTIVE) {
        it->second.status = ParentOrderStatus::PAUSED;
        return true;
    }
    return false;
}

bool OrderSlicer::resume_parent(uint64_t parent_id) {
    auto it = parents_.find(parent_id);
    if (it == parents_.end()) return false;
    if (it->second.status == ParentOrderStatus::PAUSED) {
        it->second.status = ParentOrderStatus::ACTIVE;
        return true;
    }
    return false;
}

bool OrderSlicer::cancel_parent(uint64_t parent_id, std::vector<ChildOrderAction>& cancel_actions) {
    auto it = parents_.find(parent_id);
    if (it == parents_.end()) return false;
    ParentOrder& p = it->second;
    if (p.status == ParentOrderStatus::COMPLETED || p.status == ParentOrderStatus::CANCELLED) {
        return false;
    }

    p.status = ParentOrderStatus::CANCELLED;
    for (const auto& kv : p.active_children) {
        ChildOrderAction a;
        a.action = ChildActionType::CANCEL;
        a.parent_id = p.id;
        a.child_id = kv.first;
        cancel_actions.push_back(a);
    }
    p.active_children.clear();
    p.working_qty = 0;
    return true;
}

const ParentOrder* OrderSlicer::get_parent(uint64_t parent_id) const {
    auto it = parents_.find(parent_id);
    return it != parents_.end() ? &it->second : nullptr;
}

std::vector<ParentOrder> OrderSlicer::all_orders() const {
    std::vector<ParentOrder> list;
    list.reserve(parents_.size());
    for (const auto& kv : parents_) list.push_back(kv.second);
    return list;
}

json::Value OrderSlicer::to_json() const {
    json::Value arr = json::Value::array();
    for (const auto& kv : parents_) {
        arr.push(kv.second.to_json());
    }
    return arr;
}
