#include "nl_summarizer.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <regex>
#include <sstream>

const char* fact_type_name(FactType type) {
    switch (type) {
        case FactType::PriceMove:      return "PriceMove";
        case FactType::SpreadChange:   return "SpreadChange";
        case FactType::ImbalanceShift: return "ImbalanceShift";
        case FactType::LiquidityWall:  return "LiquidityWall";
        case FactType::LiquidityVoid:  return "LiquidityVoid";
        case FactType::SpoofAlert:     return "SpoofAlert";
        case FactType::VolumeSpike:    return "VolumeSpike";
        case FactType::MMRiskEvent:    return "MMRiskEvent";
    }
    return "Unknown";
}

const char* severity_name(Severity sev) {
    switch (sev) {
        case Severity::Info:     return "info";
        case Severity::Notable:  return "notable";
        case Severity::Critical: return "critical";
    }
    return "info";
}

const char* summary_style_name(SummaryStyle style) {
    switch (style) {
        case SummaryStyle::Concise:   return "Concise";
        case SummaryStyle::Detailed:  return "Detailed";
        case SummaryStyle::Technical: return "Technical";
    }
    return "Detailed";
}

json::Value Fact::to_json() const {
    json::Value v = json::Value::object();
    v.set("type", fact_type_name(type));
    v.set("value", value);
    v.set("unit", unit);
    v.set("severity", severity_name(severity));
    v.set("timestamp_us", static_cast<long long>(ts_us));
    v.set("subject", subject);
    v.set("detail", detail);
    return v;
}

SpoofAlert::SpoofAlert(const Alert& alert, uint64_t participant)
    : alert_id(alert.seq),
      participant_id(participant),
      score(alert.score),
      ts_us(alert.ts_us),
      evidence_orders(alert.related_orders) {
    if (evidence_orders.empty() && alert.order_id != 0) {
        evidence_orders.push_back(alert.order_id);
    }
    for (const auto& sig : alert.signals) {
        if (sig.fired()) {
            evidence_signals.push_back(sig.name + ": " + sig.detail);
            if (pattern_type.empty()) {
                if (sig.name.find("layer") != std::string::npos) pattern_type = "layering";
                else if (sig.name.find("rapid_cancel") != std::string::npos) pattern_type = "rapid cancellation";
                else if (sig.name.find("repeat") != std::string::npos) pattern_type = "repeated order placement";
            }
        }
    }
    if (pattern_type.empty()) {
        pattern_type = "anomalous quote manipulation";
    }
}

BookStateInput BookStateInput::from_snapshot(const L2Snapshot& snap) {
    BookStateInput b;
    b.best_bid = snap.best_bid;
    b.best_ask = snap.best_ask;
    b.spread = snap.spread;
    b.mid = snap.mid_price;
    b.bids = snap.bids;
    b.asks = snap.asks;

    Quantity b_depth = 0;
    for (const auto& l : snap.bids) b_depth += l.total_qty;
    Quantity a_depth = 0;
    for (const auto& l : snap.asks) a_depth += l.total_qty;

    b.bid_depth = b_depth;
    b.ask_depth = a_depth;
    b.total_depth = b_depth + a_depth;

    if (b_depth + a_depth > 0) {
        b.imbalance = static_cast<double>(static_cast<int64_t>(b_depth) - static_cast<int64_t>(a_depth)) /
                      static_cast<double>(b_depth + a_depth);
    } else {
        b.imbalance = 0.0;
    }
    return b;
}

MarketMakerStatsInput MarketMakerStatsInput::from_stats(const MMStats& stats) {
    MarketMakerStatsInput m;
    m.participant_id = stats.participant_id;
    m.inventory = stats.inventory;
    m.realized_pnl = stats.realized_pnl;
    m.unrealized_pnl = stats.unrealized_pnl;
    m.total_pnl = stats.realized_pnl + stats.unrealized_pnl;
    m.fill_rate = stats.fill_rate;
    m.quote_uptime = stats.quote_uptime;
    if (stats.killed) {
        m.risk_events.push_back("KillSwitchTriggered");
    }
    if (stats.risk_blocks > 0) {
        m.risk_events.push_back("RiskLimitsActive");
    }
    return m;
}

std::string Summary::to_json() const {
    json::Value root = json::Value::object();
    root.set("summary", text);

    json::Value facts_arr = json::Value::array();
    for (const auto& f : facts) {
        facts_arr.push(f.to_json());
    }
    root.set("facts", std::move(facts_arr));
    root.set("generated_at", static_cast<long long>(generated_at_us));
    root.set("renderer", renderer);
    root.set("style", summary_style_name(style));

    return json::dump(root);
}

bool SummarizerConfig::valid(std::string* err) const {
    if (tick_size <= 0.0) {
        if (err) *err = "tick_size must be positive";
        return false;
    }
    if (max_sentences == 0) {
        if (err) *err = "max_sentences must be greater than 0";
        return false;
    }
    if (price_move_notable_ticks <= 0.0 || price_move_critical_ticks <= price_move_notable_ticks) {
        if (err) *err = "price_move thresholds must be strictly positive and critical > notable";
        return false;
    }
    if (spread_mult_notable <= 1.0 || spread_mult_critical <= spread_mult_notable) {
        if (err) *err = "spread_mult thresholds must be > 1.0 and critical > notable";
        return false;
    }
    if (volume_spike_zscore_notable <= 0.0 || volume_spike_zscore_critical <= volume_spike_zscore_notable) {
        if (err) *err = "volume_spike z-score thresholds must be > 0.0 and critical > notable";
        return false;
    }
    if (spoof_score_notable <= 0.0 || spoof_score_critical <= spoof_score_notable) {
        if (err) *err = "spoof_score thresholds must be > 0.0 and critical > notable";
        return false;
    }
    return true;
}

SummarizerConfig SummarizerConfig::default_config() {
    return SummarizerConfig{};
}

// ============================================================================
// Formatting Utilities
// ============================================================================

std::string TemplateRenderer::format_quantity(uint64_t qty) {
    std::string s = std::to_string(qty);
    int n = static_cast<int>(s.length()) - 3;
    while (n > 0) {
        s.insert(n, ",");
        n -= 3;
    }
    return s;
}

std::string TemplateRenderer::format_price(double price, int precision) {
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(precision) << price;
    return ss.str();
}

std::string TemplateRenderer::format_percent(double pct, bool show_sign) {
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    if (show_sign && pct > 0.0) {
        ss << "+";
    }
    ss << pct << "%";
    return ss.str();
}

std::string TemplateRenderer::format_timestamp(uint64_t ts_us) {
    uint64_t total_sec = ts_us / 1000000ULL;
    uint64_t us_rem = ts_us % 1000000ULL;
    uint64_t sec = total_sec % 60ULL;
    uint64_t min = (total_sec / 60ULL) % 60ULL;
    uint64_t hr = (total_sec / 3600ULL) % 24ULL;

    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02llu:%02llu:%02llu.%03llu",
                  static_cast<unsigned long long>(hr),
                  static_cast<unsigned long long>(min),
                  static_cast<unsigned long long>(sec),
                  static_cast<unsigned long long>(us_rem / 1000ULL));
    return std::string(buf);
}

// ============================================================================
// Deterministic Template Renderer Implementation
// ============================================================================

std::string TemplateRenderer::render_periodic(const std::vector<Fact>& facts,
                                              const SummaryInput& in,
                                              const SummarizerConfig& cfg) {
    std::vector<std::string> sentences;

    // Check if conditions are quiet (no notable or critical facts)
    bool has_notable = false;
    for (const auto& f : facts) {
        if (f.severity == Severity::Notable || f.severity == Severity::Critical) {
            has_notable = true;
            break;
        }
    }

    if (!has_notable) {
        std::string s = "Market conditions remained quiet with no notable price movement, spread deviations, or anomalous activity across the observation window.";
        if (in.book && in.book->mid) {
            s += " " + in.symbol + " traded stably around " + format_price(*in.book->mid, cfg.price_precision);
            if (in.book->spread) {
                s += " with a spread of " + format_price(*in.book->spread, cfg.price_precision) + ".";
            } else {
                s += ".";
            }
        }
        if (in.trades && in.trades->volume > 0) {
            s += " Total volume was " + format_quantity(in.trades->volume) + " units across " +
                 std::to_string(in.trades->trade_count) + " trade(s).";
        }
        return s;
    }

    // 1. Price action sentence
    if (in.trades) {
        std::string s;
        if (cfg.style == SummaryStyle::Concise) {
            s = in.symbol + " moved " + format_price(in.trades->price_change, cfg.price_precision) + " (" +
                format_percent(in.trades->price_change_pct) + ")";
            if (in.book && in.book->mid) {
                s += " closing at mid " + format_price(*in.book->mid, cfg.price_precision) + ".";
            } else {
                s += ".";
            }
        } else if (cfg.style == SummaryStyle::Technical) {
            double tick_move = in.trades->price_change / cfg.tick_size;
            s = in.symbol + " recorded a net price displacement of " + format_price(in.trades->price_change, cfg.price_precision) +
                " (" + format_price(tick_move, 1) + " ticks, " + format_percent(in.trades->price_change_pct) +
                ") across range [" + format_price(in.trades->low, cfg.price_precision) + ", " +
                format_price(in.trades->high, cfg.price_precision) + "] with VWAP at " +
                format_price(in.trades->vwap, cfg.price_precision) + ".";
        } else {
            // Detailed
            s = in.symbol + " moved " + format_price(in.trades->price_change, cfg.price_precision) + " (" +
                format_percent(in.trades->price_change_pct) + ") between a low of " +
                format_price(in.trades->low, cfg.price_precision) + " and a high of " +
                format_price(in.trades->high, cfg.price_precision) + ", with VWAP of " +
                format_price(in.trades->vwap, cfg.price_precision) + ".";
        }
        sentences.push_back(s);
    } else if (in.book && in.book->mid) {
        sentences.push_back(in.symbol + " quoted at mid " + format_price(*in.book->mid, cfg.price_precision) +
                            " (bid " + format_price(in.book->best_bid.value_or(0.0), cfg.price_precision) +
                            ", ask " + format_price(in.book->best_ask.value_or(0.0), cfg.price_precision) + ").");
    }

    // 2. Spread & Depth Liquidity sentence
    if (in.book) {
        std::string s;
        double spread_val = in.book->spread.value_or(0.0);
        uint64_t b_depth = in.book->bid_depth.value_or(0);
        uint64_t a_depth = in.book->ask_depth.value_or(0);
        double imb = in.book->imbalance.value_or(0.0);

        if (cfg.style == SummaryStyle::Concise) {
            s = "Spread was " + format_price(spread_val, cfg.price_precision) + " with depth of " +
                format_quantity(b_depth) + " bid vs " + format_quantity(a_depth) + " ask.";
        } else if (cfg.style == SummaryStyle::Technical) {
            s = "Quote spread settled at " + format_price(spread_val, cfg.price_precision) +
                " with order book imbalance of " + format_percent(imb * 100.0, true) +
                " across aggregate depth of " + format_quantity(b_depth) + " bid and " +
                format_quantity(a_depth) + " ask.";
        } else {
            s = "Spread stood at " + format_price(spread_val, cfg.price_precision) + " with depth at " +
                format_quantity(b_depth) + " on the bid and " + format_quantity(a_depth) +
                " on the ask (imbalance " + format_percent(imb * 100.0, true) + ").";
        }
        sentences.push_back(s);
    }

    // 3. Liquidity Structure (Walls & Voids)
    if (in.liquidity) {
        std::vector<std::string> liq_notes;
        if (in.liquidity->bid_wall_qty && in.liquidity->bid_wall_price) {
            liq_notes.push_back("a bid wall of " + format_quantity(*in.liquidity->bid_wall_qty) + " at " +
                                format_price(*in.liquidity->bid_wall_price, cfg.price_precision));
        }
        if (in.liquidity->ask_wall_qty && in.liquidity->ask_wall_price) {
            liq_notes.push_back("an ask wall of " + format_quantity(*in.liquidity->ask_wall_qty) + " at " +
                                format_price(*in.liquidity->ask_wall_price, cfg.price_precision));
        }
        if (in.liquidity->bid_void) {
            liq_notes.push_back("a liquidity void on the bid side");
        }
        if (in.liquidity->ask_void) {
            liq_notes.push_back("a liquidity void on the ask side");
        }

        if (!liq_notes.empty()) {
            std::string s = "Order book structure revealed ";
            for (size_t i = 0; i < liq_notes.size(); ++i) {
                if (i > 0) s += (i + 1 == liq_notes.size() ? " and " : ", ");
                s += liq_notes[i];
            }
            s += ".";
            sentences.push_back(s);
        }
    }

    // 4. Volume and Intensity
    if (in.trades && in.trades->volume > 0) {
        std::string s;
        if (cfg.style == SummaryStyle::Concise) {
            s = "Session volume reached " + format_quantity(in.trades->volume) + " units over " +
                std::to_string(in.trades->trade_count) + " trade(s).";
        } else if (cfg.style == SummaryStyle::Technical) {
            s = "Trading flow registered " + format_quantity(in.trades->volume) + " units (" +
                format_quantity(in.trades->buy_volume) + " buy-initiated, " +
                format_quantity(in.trades->sell_volume) + " sell-initiated) through " +
                std::to_string(in.trades->trade_count) + " execution(s).";
        } else {
            s = "Trading volume totaled " + format_quantity(in.trades->volume) + " units across " +
                std::to_string(in.trades->trade_count) + " transaction(s).";
        }
        sentences.push_back(s);
    }

    // 5. Surveillance & Alerts
    if (!in.alerts.empty()) {
        std::string s;
        const auto& a = in.alerts.front();
        std::string side_str = (a.side == OrderSide::BUY ? "buy" : "sell");
        s = "Surveillance identified a pattern consistent with " + a.pattern_type + " on the " +
            side_str + " side with an anomaly score of " + format_price(a.score, 1) +
            "/100 (statistical indicator, not proof of intent).";
        sentences.push_back(s);
    }

    // 6. Market Maker Performance / Risk events
    if (in.mm) {
        std::string s;
        if (!in.mm->risk_events.empty()) {
            s = "Market maker risk event recorded: " + in.mm->risk_events.front() +
                ", with inventory standing at " + std::to_string(in.mm->inventory) + " units.";
        } else {
            s = "Market maker inventory closed at " + std::to_string(in.mm->inventory) +
                " units with total PnL of " + format_price(in.mm->total_pnl, cfg.price_precision) +
                " and quote uptime of " + format_percent(in.mm->quote_uptime * 100.0, false) + ".";
        }
        sentences.push_back(s);
    }

    // Cap sentences to max_sentences
    size_t cap = std::min(sentences.size(), cfg.max_sentences);
    std::string out;
    for (size_t i = 0; i < cap; ++i) {
        if (i > 0) out += " ";
        out += sentences[i];
    }
    return out;
}

std::string TemplateRenderer::render_alert(const SpoofAlert& a,
                                           const std::vector<Fact>& /*facts*/,
                                           const SummarizerConfig& cfg) {
    std::string side_str = (a.side == OrderSide::BUY ? "buy" : "sell");
    std::string p_type = a.pattern_type.empty() ? "layering and rapid cancellation" : a.pattern_type;

    std::ostringstream ss;
    ss << "Participant " << a.participant_id << " exhibited order submission patterns on the "
       << side_str << " side consistent with " << p_type << ". ";

    ss << "The behavior registered an anomaly score of " << format_price(a.score, 1) << "/100. ";

    if (!a.evidence_orders.empty()) {
        ss << "Evidence reflects " << a.evidence_orders.size() << " order(s)";
        if (a.cancel_lifetime_ms > 0.0) {
            ss << " cancelled within an average lifetime of "
               << format_price(a.cancel_lifetime_ms, 1) << " ms of placement";
        }
        ss << ". ";
    }

    if (a.opposite_trade_id.has_value()) {
        ss << "An execution on the opposite side (order " << *a.opposite_trade_id
           << ") coincided with the quote withdrawal. ";
    }

    ss << "Notice: This flag is an automated statistical pattern indicator based on heuristic anomaly thresholds, "
       << "and does not constitute proof of intent or market manipulation.";

    return ss.str();
}

std::string TemplateRenderer::render_session_report(const std::vector<Fact>& facts,
                                                    const SummaryInput& in,
                                                    const SummarizerConfig& cfg) {
    std::ostringstream ss;
    ss << "# Market Session Report: " << in.symbol << "\n\n";
    ss << "Generated at: " << format_timestamp(in.window.t1_us)
       << " | Window: [" << format_timestamp(in.window.t0_us)
       << " - " << format_timestamp(in.window.t1_us) << "]\n\n";

    // --- 1. Overview ---
    ss << "## 1. Overview\n\n";
    if (in.trades) {
        ss << "- **Price Change:** " << format_price(in.trades->price_change, cfg.price_precision)
           << " (" << format_percent(in.trades->price_change_pct) << ")\n";
        ss << "- **Session Range:** Low " << format_price(in.trades->low, cfg.price_precision)
           << " - High " << format_price(in.trades->high, cfg.price_precision) << "\n";
        ss << "- **VWAP:** " << format_price(in.trades->vwap, cfg.price_precision) << "\n";
        ss << "- **Total Volume:** " << format_quantity(in.trades->volume)
           << " (" << format_quantity(in.trades->buy_volume) << " buy / "
           << format_quantity(in.trades->sell_volume) << " sell)\n";
        ss << "- **Trade Count:** " << in.trades->trade_count << "\n\n";
    } else if (in.book && in.book->mid) {
        ss << "Mid-price settled at " << format_price(*in.book->mid, cfg.price_precision) << ".\n\n";
    } else {
        ss << "No trade executions were recorded during this window.\n\n";
    }

    // --- 2. Liquidity & Depth ---
    ss << "## 2. Liquidity & Depth\n\n";
    if (in.book) {
        ss << "- **Best Bid:** " << format_price(in.book->best_bid.value_or(0.0), cfg.price_precision)
           << " | **Best Ask:** " << format_price(in.book->best_ask.value_or(0.0), cfg.price_precision) << "\n";
        ss << "- **Spread:** " << format_price(in.book->spread.value_or(0.0), cfg.price_precision) << "\n";
        ss << "- **Top Book Depth:** Bid " << format_quantity(in.book->bid_depth.value_or(0))
           << " | Ask " << format_quantity(in.book->ask_depth.value_or(0)) << "\n";
        ss << "- **Depth Imbalance:** "
           << format_percent(in.book->imbalance.value_or(0.0) * 100.0, true) << "\n";
    }
    if (in.liquidity) {
        if (in.liquidity->bid_wall_qty && in.liquidity->bid_wall_price) {
            ss << "- **Bid Liquidity Wall:** " << format_quantity(*in.liquidity->bid_wall_qty)
               << " @ " << format_price(*in.liquidity->bid_wall_price, cfg.price_precision) << "\n";
        }
        if (in.liquidity->ask_wall_qty && in.liquidity->ask_wall_price) {
            ss << "- **Ask Liquidity Wall:** " << format_quantity(*in.liquidity->ask_wall_qty)
               << " @ " << format_price(*in.liquidity->ask_wall_price, cfg.price_precision) << "\n";
        }
        if (in.liquidity->bid_void) ss << "- **Notice:** Localized liquidity void on the bid side.\n";
        if (in.liquidity->ask_void) ss << "- **Notice:** Localized liquidity void on the ask side.\n";
    }
    ss << "\n";

    // --- 3. Alerts & Surveillance ---
    ss << "## 3. Alerts & Surveillance\n\n";
    if (in.alerts.empty()) {
        ss << "No spoofing or manipulation flags were raised during this window.\n\n";
    } else {
        for (const auto& a : in.alerts) {
            std::string side_str = (a.side == OrderSide::BUY ? "BUY" : "SELL");
            ss << "### Alert #" << a.alert_id << " (Score " << format_price(a.score, 1) << "/100)\n\n";
            ss << "- **Participant:** " << a.participant_id << "\n";
            ss << "- **Side:** " << side_str << "\n";
            ss << "- **Pattern:** Pattern consistent with " << a.pattern_type << "\n";
            if (!a.evidence_orders.empty()) {
                ss << "- **Evidence Orders:** " << a.evidence_orders.size() << " order(s)\n";
            }
            if (!a.evidence_signals.empty()) {
                ss << "- **Signals:**\n";
                for (const auto& sig : a.evidence_signals) {
                    ss << "  - " << sig << "\n";
                }
            }
            ss << "- *Disclaimer:* Statistical anomaly detection only; does not establish intent or culpability.\n\n";
        }
    }

    // --- 4. Market Maker Performance ---
    if (in.mm) {
        ss << "## 4. Market Maker Performance\n\n";
        ss << "- **Participant ID:** " << in.mm->participant_id << "\n";
        ss << "- **Inventory:** " << in.mm->inventory << " units\n";
        ss << "- **Realized PnL:** " << format_price(in.mm->realized_pnl, cfg.price_precision) << "\n";
        ss << "- **Unrealized PnL:** " << format_price(in.mm->unrealized_pnl, cfg.price_precision) << "\n";
        ss << "- **Total PnL:** " << format_price(in.mm->total_pnl, cfg.price_precision) << "\n";
        ss << "- **Fill Rate:** " << format_percent(in.mm->fill_rate * 100.0, false) << "\n";
        ss << "- **Quote Uptime:** " << format_percent(in.mm->quote_uptime * 100.0, false) << "\n";
        if (!in.mm->risk_events.empty()) {
            ss << "- **Risk Events:**\n";
            for (const auto& r : in.mm->risk_events) {
                ss << "  - " << r << "\n";
            }
        }
        ss << "\n";
    }

    // --- 5. Fact Attribution Audit Trail ---
    ss << "## 5. Audit Trail & Extracted Facts (" << facts.size() << ")\n\n";
    for (const auto& f : facts) {
        ss << "- `[" << severity_name(f.severity) << "]` **" << fact_type_name(f.type)
           << "** (" << f.subject << "): " << format_price(f.value, cfg.price_precision) << " " << f.unit
           << " — *" << f.detail << "*\n";
    }

    return ss.str();
}

// ============================================================================
// Number Fidelity Validator
// ============================================================================

std::vector<double> NumberValidator::extract_numbers(const std::string& text) {
    std::vector<double> numbers;
    // Regex matches numbers like 100, 100.25, -5.4, +2.1, 1,000, 100%
    std::regex num_regex(R"([-+]?(?:\d{1,3}(?:,\d{3})+|\d+)(?:\.\d+)?)");
    auto words_begin = std::sregex_iterator(text.begin(), text.end(), num_regex);
    auto words_end = std::sregex_iterator();

    for (std::sregex_iterator i = words_begin; i != words_end; ++i) {
        std::string match_str = (*i).str();
        // Remove commas
        match_str.erase(std::remove(match_str.begin(), match_str.end(), ','), match_str.end());
        try {
            double val = std::stod(match_str);
            numbers.push_back(val);
        } catch (...) {
            // ignore non-convertible
        }
    }
    return numbers;
}

bool NumberValidator::validate(const std::string& text,
                               const std::vector<Fact>& facts,
                               const SummaryInput& in,
                               double rel_tolerance,
                               double abs_tolerance) {
    std::vector<double> extracted = extract_numbers(text);

    // Build the set of allowed numbers from facts and input
    std::vector<double> allowed;
    allowed.reserve(128);

    // Always allowed structural or common numbers
    allowed.push_back(0.0);
    allowed.push_back(1.0);
    allowed.push_back(2.0);
    allowed.push_back(3.0);
    allowed.push_back(4.0);
    allowed.push_back(5.0);
    allowed.push_back(6.0);
    allowed.push_back(100.0); // e.g. for /100 score or percentage

    // From Facts
    for (const auto& f : facts) {
        allowed.push_back(f.value);
        allowed.push_back(std::abs(f.value));
        // In case value is represented as percentage (x100)
        allowed.push_back(f.value * 100.0);
        allowed.push_back(std::abs(f.value * 100.0));
        // Or if value was in basis points or fractional
        if (f.value != 0.0) allowed.push_back(f.value / 100.0);
    }

    // From Book
    if (in.book) {
        if (in.book->best_bid) allowed.push_back(*in.book->best_bid);
        if (in.book->best_ask) allowed.push_back(*in.book->best_ask);
        if (in.book->spread) allowed.push_back(*in.book->spread);
        if (in.book->mid) allowed.push_back(*in.book->mid);
        if (in.book->bid_depth) allowed.push_back(static_cast<double>(*in.book->bid_depth));
        if (in.book->ask_depth) allowed.push_back(static_cast<double>(*in.book->ask_depth));
        if (in.book->total_depth) allowed.push_back(static_cast<double>(*in.book->total_depth));
        if (in.book->imbalance) {
            allowed.push_back(*in.book->imbalance);
            allowed.push_back(std::abs(*in.book->imbalance));
            allowed.push_back(*in.book->imbalance * 100.0);
            allowed.push_back(std::abs(*in.book->imbalance * 100.0));
        }
    }

    // From Trades
    if (in.trades) {
        allowed.push_back(static_cast<double>(in.trades->volume));
        allowed.push_back(in.trades->vwap);
        allowed.push_back(in.trades->high);
        allowed.push_back(in.trades->low);
        allowed.push_back(static_cast<double>(in.trades->trade_count));
        allowed.push_back(in.trades->price_change);
        allowed.push_back(std::abs(in.trades->price_change));
        allowed.push_back(in.trades->price_change_pct);
        allowed.push_back(std::abs(in.trades->price_change_pct));
        allowed.push_back(static_cast<double>(in.trades->buy_volume));
        allowed.push_back(static_cast<double>(in.trades->sell_volume));
    }

    // From Liquidity
    if (in.liquidity) {
        allowed.push_back(in.liquidity->depth_near_mid);
        if (in.liquidity->bid_wall_price) allowed.push_back(*in.liquidity->bid_wall_price);
        if (in.liquidity->bid_wall_qty) allowed.push_back(static_cast<double>(*in.liquidity->bid_wall_qty));
        if (in.liquidity->ask_wall_price) allowed.push_back(*in.liquidity->ask_wall_price);
        if (in.liquidity->ask_wall_qty) allowed.push_back(static_cast<double>(*in.liquidity->ask_wall_qty));
        allowed.push_back(in.liquidity->imbalance_trend);
    }

    // From Alerts
    for (const auto& a : in.alerts) {
        allowed.push_back(static_cast<double>(a.alert_id));
        allowed.push_back(static_cast<double>(a.participant_id));
        allowed.push_back(a.score);
        allowed.push_back(static_cast<double>(a.evidence_orders.size()));
        allowed.push_back(a.cancel_lifetime_ms);
        for (auto oid : a.evidence_orders) {
            allowed.push_back(static_cast<double>(oid));
        }
        if (a.opposite_trade_id) allowed.push_back(static_cast<double>(*a.opposite_trade_id));
    }

    // From Market Maker
    if (in.mm) {
        allowed.push_back(static_cast<double>(in.mm->participant_id));
        allowed.push_back(static_cast<double>(in.mm->inventory));
        allowed.push_back(std::abs(static_cast<double>(in.mm->inventory)));
        allowed.push_back(in.mm->realized_pnl);
        allowed.push_back(in.mm->unrealized_pnl);
        allowed.push_back(in.mm->total_pnl);
        allowed.push_back(in.mm->fill_rate);
        allowed.push_back(in.mm->fill_rate * 100.0);
        allowed.push_back(in.mm->quote_uptime);
        allowed.push_back(in.mm->quote_uptime * 100.0);
    }

    // Now test every extracted number
    for (double num : extracted) {
        bool match = false;
        for (double valid_num : allowed) {
            double diff = std::abs(num - valid_num);
            if (diff <= abs_tolerance) {
                match = true;
                break;
            }
            double denom = std::max(1.0, std::abs(valid_num));
            if (diff / denom <= rel_tolerance) {
                match = true;
                break;
            }
        }
        if (!match) {
            return false; // Found a hallucinated number!
        }
    }

    return true;
}

// ============================================================================
// LLM Renderer Implementation
// ============================================================================

LLMRenderer::LLMRenderer(std::shared_ptr<ILLMClient> client)
    : client_(std::move(client)), fallback_() {}

std::string LLMRenderer::prompt_for_facts(const std::vector<Fact>& facts,
                                          const SummaryInput& in,
                                          const SummarizerConfig& cfg,
                                          SummaryType type) const {
    std::ostringstream ss;
    ss << "You are a financial market summary writer. You MUST follow these strict rules:\n"
       << "1. Use ONLY the supplied structured facts and numbers below.\n"
       << "2. Never invent numbers, facts, or external events.\n"
       << "3. Tone must be strictly neutral and factual with no predictions or investment advice.\n"
       << "4. Use hedged phrasing for alerts (e.g., 'pattern consistent with layering', 'statistical indicator').\n\n";

    ss << "Symbol: " << in.symbol << "\n";
    ss << "Style: " << summary_style_name(cfg.style) << "\n";
    ss << "Max sentences: " << cfg.max_sentences << "\n\n";

    ss << "FACTS:\n";
    for (const auto& f : facts) {
        ss << "- [" << fact_type_name(f.type) << "] " << f.subject << " = " << f.value
           << " (" << f.unit << "), severity: " << severity_name(f.severity)
           << ", detail: " << f.detail << "\n";
    }

    if (type == SummaryType::AlertExplanation && !in.alerts.empty()) {
        const auto& a = in.alerts.front();
        ss << "\nAlert Detail: Participant " << a.participant_id
           << ", side: " << (a.side == OrderSide::BUY ? "BUY" : "SELL")
           << ", score: " << a.score << ", pattern: " << a.pattern_type << "\n";
    }

    return ss.str();
}

std::string LLMRenderer::render_periodic(const std::vector<Fact>& facts,
                                         const SummaryInput& in,
                                         const SummarizerConfig& cfg) {
    if (!client_) {
        last_used_fallback_ = true;
        return fallback_.render_periodic(facts, in, cfg);
    }

    std::string prompt = prompt_for_facts(facts, in, cfg, SummaryType::Periodic);
    std::string err;
    std::string text = client_->complete("You are a financial NLP market summarizer.", prompt, &err);

    if (text.empty() || !err.empty()) {
        last_used_fallback_ = true;
        return fallback_.render_periodic(facts, in, cfg);
    }

    // Run number fidelity validation
    if (!NumberValidator::validate(text, facts, in)) {
        last_used_fallback_ = true;
        return fallback_.render_periodic(facts, in, cfg);
    }

    last_used_fallback_ = false;
    return text;
}

std::string LLMRenderer::render_alert(const SpoofAlert& a,
                                      const std::vector<Fact>& facts,
                                      const SummarizerConfig& cfg) {
    if (!client_) {
        last_used_fallback_ = true;
        return fallback_.render_alert(a, facts, cfg);
    }

    SummaryInput in_copy;
    in_copy.alerts.push_back(a);
    std::string prompt = prompt_for_facts(facts, in_copy, cfg, SummaryType::AlertExplanation);
    std::string err;
    std::string text = client_->complete("You are a market surveillance alert explainer.", prompt, &err);

    if (text.empty() || !err.empty()) {
        last_used_fallback_ = true;
        return fallback_.render_alert(a, facts, cfg);
    }

    if (!NumberValidator::validate(text, facts, in_copy)) {
        last_used_fallback_ = true;
        return fallback_.render_alert(a, facts, cfg);
    }

    last_used_fallback_ = false;
    return text;
}

std::string LLMRenderer::render_session_report(const std::vector<Fact>& facts,
                                               const SummaryInput& in,
                                               const SummarizerConfig& cfg) {
    if (!client_) {
        last_used_fallback_ = true;
        return fallback_.render_session_report(facts, in, cfg);
    }

    std::string prompt = prompt_for_facts(facts, in, cfg, SummaryType::SessionReport);
    std::string err;
    std::string text = client_->complete("You are a financial session report generator.", prompt, &err);

    if (text.empty() || !err.empty()) {
        last_used_fallback_ = true;
        return fallback_.render_session_report(facts, in, cfg);
    }

    if (!NumberValidator::validate(text, facts, in)) {
        last_used_fallback_ = true;
        return fallback_.render_session_report(facts, in, cfg);
    }

    last_used_fallback_ = false;
    return text;
}

// ============================================================================
// NLSummarizer Class Implementation
// ============================================================================

NLSummarizer::NLSummarizer(SummarizerConfig cfg, std::unique_ptr<ITextRenderer> renderer)
    : cfg_(std::move(cfg)), renderer_(std::move(renderer)) {
    if (!renderer_) {
        if (cfg_.renderer == RendererChoice::LLM) {
            renderer_ = std::make_unique<LLMRenderer>();
        } else {
            renderer_ = std::make_unique<TemplateRenderer>();
        }
    }
}

std::vector<Fact> NLSummarizer::extract_facts(const SummaryInput& in) const {
    std::vector<Fact> facts;
    uint64_t now_us = in.window.t1_us;

    // 1. PriceMove
    if (in.trades) {
        double d_price = in.trades->price_change;
        double ticks = std::abs(d_price) / cfg_.tick_size;
        Severity sev = Severity::Info;
        if (ticks >= cfg_.price_move_critical_ticks) {
            sev = Severity::Critical;
        } else if (ticks >= cfg_.price_move_notable_ticks) {
            sev = Severity::Notable;
        }

        Fact f;
        f.type = FactType::PriceMove;
        f.value = d_price;
        f.unit = "pts";
        f.severity = sev;
        f.ts_us = now_us;
        f.subject = "mid_price";
        f.detail = "Net price move of " + TemplateRenderer::format_price(d_price, cfg_.price_precision) +
                   " (" + TemplateRenderer::format_percent(in.trades->price_change_pct) +
                   ") over window.";
        facts.push_back(f);
    } else if (in.book && in.prev_book && in.book->mid && in.prev_book->mid) {
        double d_price = *in.book->mid - *in.prev_book->mid;
        double ticks = std::abs(d_price) / cfg_.tick_size;
        Severity sev = Severity::Info;
        if (ticks >= cfg_.price_move_critical_ticks) {
            sev = Severity::Critical;
        } else if (ticks >= cfg_.price_move_notable_ticks) {
            sev = Severity::Notable;
        }

        Fact f;
        f.type = FactType::PriceMove;
        f.value = d_price;
        f.unit = "pts";
        f.severity = sev;
        f.ts_us = now_us;
        f.subject = "mid_price";
        f.detail = "Mid price changed by " + TemplateRenderer::format_price(d_price, cfg_.price_precision) + " pts.";
        facts.push_back(f);
    }

    // 2. SpreadChange
    if (in.book && in.book->spread) {
        double s = *in.book->spread;
        double base_s = in.baseline_spread.value_or(0.0);
        if (base_s <= 0.0 && in.prev_book && in.prev_book->spread) {
            base_s = *in.prev_book->spread;
        }

        Severity sev = Severity::Info;
        double mult = 1.0;
        if (base_s > 0.0) {
            mult = s / base_s;
            if (mult >= cfg_.spread_mult_critical) {
                sev = Severity::Critical;
            } else if (mult >= cfg_.spread_mult_notable || mult <= (1.0 / cfg_.spread_mult_notable)) {
                sev = Severity::Notable;
            }
        }

        Fact f;
        f.type = FactType::SpreadChange;
        f.value = s;
        f.unit = "pts";
        f.severity = sev;
        f.ts_us = now_us;
        f.subject = "spread";
        f.detail = "Spread is " + TemplateRenderer::format_price(s, cfg_.price_precision) +
                   (base_s > 0.0 ? (" (" + TemplateRenderer::format_price(mult, 2) + "x baseline).") : ".");
        facts.push_back(f);
    }

    // 3. ImbalanceShift
    if (in.book && in.book->imbalance) {
        double imb = *in.book->imbalance;
        Severity sev = Severity::Info;
        double shift = 0.0;

        if (in.prev_book && in.prev_book->imbalance) {
            shift = imb - *in.prev_book->imbalance;
            if (std::abs(shift) >= cfg_.imbalance_shift_critical) {
                sev = Severity::Critical;
            } else if (std::abs(shift) >= cfg_.imbalance_shift_notable) {
                sev = Severity::Notable;
            } else if (std::abs(imb) >= 0.70) {
                sev = Severity::Notable;
            }
        } else if (std::abs(imb) >= 0.70) {
            sev = Severity::Notable;
        }

        Fact f;
        f.type = FactType::ImbalanceShift;
        f.value = imb;
        f.unit = "ratio";
        f.severity = sev;
        f.ts_us = now_us;
        f.subject = "depth_imbalance";
        f.detail = "Book depth imbalance at " + TemplateRenderer::format_percent(imb * 100.0, true) +
                   (std::abs(shift) > 0.0 ? (" (shift: " + TemplateRenderer::format_percent(shift * 100.0, true) + ").") : ".");
        facts.push_back(f);
    }

    // 4. LiquidityWall & LiquidityVoid
    if (in.liquidity) {
        Quantity avg_depth = 100;
        if (in.book && in.book->total_depth && *in.book->total_depth > 0) {
            avg_depth = std::max<Quantity>(10, *in.book->total_depth / 10);
        }

        if (in.liquidity->bid_wall_qty && in.liquidity->bid_wall_price) {
            if (*in.liquidity->bid_wall_qty >= cfg_.wall_size_multiple * avg_depth) {
                Fact f;
                f.type = FactType::LiquidityWall;
                f.value = static_cast<double>(*in.liquidity->bid_wall_qty);
                f.unit = "shares";
                f.severity = Severity::Notable;
                f.ts_us = now_us;
                f.subject = "bid_side";
                f.detail = "Bid liquidity wall of " + TemplateRenderer::format_quantity(*in.liquidity->bid_wall_qty) +
                           " at " + TemplateRenderer::format_price(*in.liquidity->bid_wall_price, cfg_.price_precision);
                facts.push_back(f);
            }
        }

        if (in.liquidity->ask_wall_qty && in.liquidity->ask_wall_price) {
            if (*in.liquidity->ask_wall_qty >= cfg_.wall_size_multiple * avg_depth) {
                Fact f;
                f.type = FactType::LiquidityWall;
                f.value = static_cast<double>(*in.liquidity->ask_wall_qty);
                f.unit = "shares";
                f.severity = Severity::Notable;
                f.ts_us = now_us;
                f.subject = "ask_side";
                f.detail = "Ask liquidity wall of " + TemplateRenderer::format_quantity(*in.liquidity->ask_wall_qty) +
                           " at " + TemplateRenderer::format_price(*in.liquidity->ask_wall_price, cfg_.price_precision);
                facts.push_back(f);
            }
        }

        if (in.liquidity->bid_void) {
            Fact f;
            f.type = FactType::LiquidityVoid;
            f.value = 1.0;
            f.unit = "bool";
            f.severity = Severity::Notable;
            f.ts_us = now_us;
            f.subject = "bid_side";
            f.detail = "Liquidity void detected on the bid side.";
            facts.push_back(f);
        }

        if (in.liquidity->ask_void) {
            Fact f;
            f.type = FactType::LiquidityVoid;
            f.value = 1.0;
            f.unit = "bool";
            f.severity = Severity::Notable;
            f.ts_us = now_us;
            f.subject = "ask_side";
            f.detail = "Liquidity void detected on the ask side.";
            facts.push_back(f);
        }
    }

    // 5. VolumeSpike
    if (in.trades && in.trades->volume > 0) {
        double v_mean = in.baseline_volume_mean.value_or(0.0);
        double v_std = in.baseline_volume_std.value_or(0.0);

        Severity sev = Severity::Info;
        double z = 0.0;
        if (v_std > 0.0) {
            z = (static_cast<double>(in.trades->volume) - v_mean) / v_std;
            if (z >= cfg_.volume_spike_zscore_critical) {
                sev = Severity::Critical;
            } else if (z >= cfg_.volume_spike_zscore_notable) {
                sev = Severity::Notable;
            }
        }

        Fact f;
        f.type = FactType::VolumeSpike;
        f.value = (v_std > 0.0 ? z : static_cast<double>(in.trades->volume));
        f.unit = (v_std > 0.0 ? "z-score" : "shares");
        f.severity = sev;
        f.ts_us = now_us;
        f.subject = "volume";
        f.detail = "Volume of " + TemplateRenderer::format_quantity(in.trades->volume) + " units" +
                   (v_std > 0.0 ? (" (" + TemplateRenderer::format_price(z, 1) + " standard deviations above baseline).") : ".");
        facts.push_back(f);
    }

    // 6. SpoofAlert
    for (const auto& a : in.alerts) {
        Severity sev = Severity::Info;
        if (a.score >= cfg_.spoof_score_critical) {
            sev = Severity::Critical;
        } else if (a.score >= cfg_.spoof_score_notable) {
            sev = Severity::Notable;
        }

        Fact f;
        f.type = FactType::SpoofAlert;
        f.value = a.score;
        f.unit = "score";
        f.severity = sev;
        f.ts_us = a.ts_us;
        f.subject = "participant_" + std::to_string(a.participant_id);
        f.detail = "Alert score " + TemplateRenderer::format_price(a.score, 1) +
                   " for pattern consistent with " + a.pattern_type + " on " +
                   (a.side == OrderSide::BUY ? "BUY" : "SELL") + " side.";
        facts.push_back(f);
    }

    // 7. MMRiskEvent
    if (in.mm) {
        for (const auto& r : in.mm->risk_events) {
            Fact f;
            f.type = FactType::MMRiskEvent;
            f.value = 1.0;
            f.unit = "event";
            f.severity = Severity::Critical;
            f.ts_us = now_us;
            f.subject = "market_maker";
            f.detail = "Market maker risk event: " + r;
            facts.push_back(f);
        }

        if (std::abs(in.mm->inventory) >= 50) {
            Fact f;
            f.type = FactType::MMRiskEvent;
            f.value = static_cast<double>(in.mm->inventory);
            f.unit = "units";
            f.severity = Severity::Notable;
            f.ts_us = now_us;
            f.subject = "market_maker";
            f.detail = "Elevated inventory position of " + std::to_string(in.mm->inventory) + " units.";
            facts.push_back(f);
        }
    }

    prioritize_facts(facts);
    return facts;
}

void NLSummarizer::prioritize_facts(std::vector<Fact>& facts) const {
    // Stable sort: Critical first, Notable second, Info third
    std::stable_sort(facts.begin(), facts.end(), [](const Fact& a, const Fact& b) {
        return static_cast<int>(a.severity) > static_cast<int>(b.severity);
    });
}

Summary NLSummarizer::summarize(const SummaryInput& in) {
    std::vector<Fact> facts = extract_facts(in);

    Summary s;
    s.facts = facts;
    s.generated_at_us = in.window.t1_us;
    s.renderer = renderer_ ? renderer_->name() : "None";
    s.style = cfg_.style;
    s.text = renderer_ ? renderer_->render_periodic(facts, in, cfg_) : "";
    return s;
}

std::string NLSummarizer::explain_alert(const SpoofAlert& a) {
    SummaryInput in;
    in.alerts.push_back(a);
    std::vector<Fact> facts = extract_facts(in);
    return renderer_ ? renderer_->render_alert(a, facts, cfg_) : "";
}

std::string NLSummarizer::explain_alert(const Alert& a) {
    SpoofAlert sa(a);
    return explain_alert(sa);
}

Summary NLSummarizer::generate_session_report(const SummaryInput& in) {
    std::vector<Fact> facts = extract_facts(in);

    Summary s;
    s.facts = facts;
    s.generated_at_us = in.window.t1_us;
    s.renderer = renderer_ ? renderer_->name() : "None";
    s.style = cfg_.style;
    s.text = renderer_ ? renderer_->render_session_report(facts, in, cfg_) : "";
    return s;
}
