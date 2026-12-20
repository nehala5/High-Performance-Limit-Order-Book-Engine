#include "order.h"

const char* status_name(OrderStatus s) {
    switch (s) {
        case OrderStatus::NEW:             return "NEW";
        case OrderStatus::OPEN:            return "OPEN";
        case OrderStatus::PARTIALLY_FILLED: return "PARTIALLY_FILLED";
        case OrderStatus::FILLED:          return "FILLED";
        case OrderStatus::CANCELLED:       return "CANCELLED";
        case OrderStatus::REJECTED:        return "REJECTED";
    }
    return "UNKNOWN";
}

const char* tif_name(TimeInForce tif) {
    switch (tif) {
        case TimeInForce::GTC:       return "GTC";
        case TimeInForce::IOC:       return "IOC";
        case TimeInForce::FOK:       return "FOK";
        case TimeInForce::POST_ONLY: return "POST_ONLY";
    }
    return "UNKNOWN";
}

const char* stp_name(SelfTradePolicy p) {
    switch (p) {
        case SelfTradePolicy::NONE:          return "NONE";
        case SelfTradePolicy::CANCEL_NEWEST: return "CANCEL_NEWEST";
        case SelfTradePolicy::CANCEL_OLDEST: return "CANCEL_OLDEST";
    }
    return "UNKNOWN";
}
