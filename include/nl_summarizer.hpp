#pragma once

#include "order.h"
#include "market_data.h"
#include "trade.h"
#include "anomaly.h"
#include "adaptive_market_maker.hpp"
#include "json.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// ============================================================================
// Natural Language (NL) Summarizer Module
//
// Converts structured order book engine states, trade metrics, liquidity signals,
// spoofing alerts, and market maker statistics into auditable, deterministic,
// human-readable summaries and explanations.
//
// Two-layer architecture:
//   1. Deterministic Fact Extraction: SummaryInput -> std::vector<Fact>
//   2. Rendering Layer: ITextRenderer (TemplateRenderer default, LLMRenderer optional)
// ============================================================================

enum class FactType : uint8_t {
    PriceMove = 0,
    SpreadChange = 1,
    ImbalanceShift = 2,
    LiquidityWall = 3,
    LiquidityVoid = 4,
    SpoofAlert = 5,
    VolumeSpike = 6,
    MMRiskEvent = 7
};

const char* fact_type_name(FactType type);

enum class Severity : uint8_t {
    Info = 0,
    Notable = 1,
    Critical = 2
};

const char* severity_name(Severity sev);

enum class SummaryStyle : uint8_t {
    Concise = 0,
    Detailed = 1,
    Technical = 2
};

const char* summary_style_name(SummaryStyle style);

enum class RendererChoice : uint8_t {
    Template = 0,
    LLM = 1
};

enum class SummaryType : uint8_t {
    Periodic = 0,
    AlertExplanation = 1,
    SessionReport = 2
};

// --- Single extracted structured fact ---------------------------------------
struct Fact {
    FactType    type = FactType::PriceMove;
    double      value = 0.0;
    std::string unit;
    Severity    severity = Severity::Info;
    uint64_t    ts_us = 0;
    Timestamp   ts{};
    std::string subject;   // e.g. "mid_price", "bid_side", participant ID
    std::string detail;

    json::Value to_json() const;
};

// --- Spoofing alert representation for NL explanation -----------------------
struct SpoofAlert {
    uint64_t alert_id = 0;
    uint64_t participant_id = 0;
    OrderSide side = OrderSide::BUY;
    double score = 0.0; // 0..100
    uint64_t ts_us = 0;
    uint64_t window_us = 0;
    std::vector<OrderId> evidence_orders;
    double cancel_lifetime_ms = 0.0;
    std::string pattern_type; // e.g. "layering", "rapid_cancellation"
    std::vector<std::string> evidence_signals;
    std::optional<OrderId> opposite_trade_id;

    SpoofAlert() = default;
    explicit SpoofAlert(const Alert& alert, uint64_t participant = 0);
};

// --- Structured input components over a time window [t0, t1] ----------------
struct TimeWindow {
    uint64_t t0_us = 0;
    uint64_t t1_us = 0;
    double duration_seconds() const {
        return t1_us >= t0_us ? (t1_us - t0_us) / 1000000.0 : 0.0;
    }
};

struct BookStateInput {
    std::optional<Price>    best_bid;
    std::optional<Price>    best_ask;
    std::optional<double>   spread;
    std::optional<Price>    mid;
    std::optional<Quantity> bid_depth;
    std::optional<Quantity> ask_depth;
    std::optional<Quantity> total_depth;
    std::optional<double>   imbalance; // [-1.0, 1.0]
    std::vector<PriceLevel> bids;
    std::vector<PriceLevel> asks;

    static BookStateInput from_snapshot(const L2Snapshot& snap);
};

struct TradeStatsInput {
    Quantity volume = 0;
    double   vwap = 0.0;
    Price    high = 0.0;
    Price    low = 0.0;
    uint64_t trade_count = 0;
    double   price_change = 0.0;     // signed price change over window
    double   price_change_pct = 0.0; // percentage change
    Quantity buy_volume = 0;
    Quantity sell_volume = 0;
};

struct LiquiditySignalsInput {
    double depth_near_mid = 0.0;
    std::optional<Price>    bid_wall_price;
    std::optional<Quantity> bid_wall_qty;
    std::optional<Price>    ask_wall_price;
    std::optional<Quantity> ask_wall_qty;
    bool bid_void = false;
    bool ask_void = false;
    double imbalance_trend = 0.0; // rate of change of depth imbalance
};

struct MarketMakerStatsInput {
    uint64_t participant_id = 0;
    int64_t  inventory = 0;
    double   realized_pnl = 0.0;
    double   unrealized_pnl = 0.0;
    double   total_pnl = 0.0;
    double   fill_rate = 0.0;
    double   quote_uptime = 0.0;
    std::vector<std::string> risk_events; // e.g. "InventoryLimitBreached", "DrawdownBreached"

    static MarketMakerStatsInput from_stats(const MMStats& stats);
};

// Single aggregated input struct over [t0, t1]
struct SummaryInput {
    std::string symbol = "LOB";
    TimeWindow  window;

    std::optional<BookStateInput>        book;
    std::optional<TradeStatsInput>       trades;
    std::optional<LiquiditySignalsInput> liquidity;
    std::vector<SpoofAlert>              alerts;
    std::optional<MarketMakerStatsInput> mm;

    // Optional reference baselines for delta comparisons
    std::optional<BookStateInput> prev_book;
    std::optional<double>         baseline_spread;
    std::optional<double>         baseline_volume_mean;
    std::optional<double>         baseline_volume_std;
};

// Output container containing text, extracted facts, and audit metadata
struct Summary {
    std::string        text;
    std::vector<Fact>  facts;
    uint64_t           generated_at_us = 0;
    std::string        renderer;
    SummaryStyle       style = SummaryStyle::Detailed;

    std::string to_json() const;
};

// --- Configuration -----------------------------------------------------------
struct LLMConfig {
    std::string model_name = "gpt-4o-mini";
    uint32_t    timeout_ms = 5000;
    uint32_t    retry_count = 2;
    std::string api_key_env = "LLM_API_KEY";
    std::string endpoint_url = "";
};

struct SummarizerConfig {
    // Thresholds for fact extraction
    double price_move_notable_ticks = 4.0;
    double price_move_critical_ticks = 10.0;
    double spread_mult_notable = 1.5;
    double spread_mult_critical = 2.5;
    double volume_spike_zscore_notable = 2.0;
    double volume_spike_zscore_critical = 3.0;
    double imbalance_shift_notable = 0.40;
    double imbalance_shift_critical = 0.70;
    double wall_size_multiple = 3.0;
    double spoof_score_notable = 60.0;
    double spoof_score_critical = 80.0;

    Price  tick_size = 0.01;
    uint64_t window_length_us = 10000000; // 10s default
    size_t max_sentences = 4;

    SummaryStyle   style = SummaryStyle::Detailed;
    RendererChoice renderer = RendererChoice::Template;
    int            price_precision = 2;

    LLMConfig llm;

    bool valid(std::string* err = nullptr) const;
    static SummarizerConfig default_config();
};

// --- Renderer Interface ------------------------------------------------------
class ITextRenderer {
public:
    virtual ~ITextRenderer() = default;

    virtual std::string render_periodic(const std::vector<Fact>& facts,
                                        const SummaryInput& in,
                                        const SummarizerConfig& cfg) = 0;

    virtual std::string render_alert(const SpoofAlert& a,
                                     const std::vector<Fact>& facts,
                                     const SummarizerConfig& cfg) = 0;

    virtual std::string render_session_report(const std::vector<Fact>& facts,
                                              const SummaryInput& in,
                                              const SummarizerConfig& cfg) = 0;

    virtual std::string name() const = 0;
};

// --- Template Renderer (Default, fully deterministic, offline) ---------------
class TemplateRenderer : public ITextRenderer {
public:
    TemplateRenderer() = default;

    std::string render_periodic(const std::vector<Fact>& facts,
                                const SummaryInput& in,
                                const SummarizerConfig& cfg) override;

    std::string render_alert(const SpoofAlert& a,
                             const std::vector<Fact>& facts,
                             const SummarizerConfig& cfg) override;

    std::string render_session_report(const std::vector<Fact>& facts,
                                      const SummaryInput& in,
                                      const SummarizerConfig& cfg) override;

    std::string name() const override { return "TemplateRenderer"; }

    // Helper formatting utilities
    static std::string format_quantity(uint64_t qty);
    static std::string format_price(double price, int precision = 2);
    static std::string format_percent(double pct, bool show_sign = true);
    static std::string format_timestamp(uint64_t ts_us);
};

// --- Client interface for LLM completions (allows testing & mocking) --------
class ILLMClient {
public:
    virtual ~ILLMClient() = default;
    virtual std::string complete(const std::string& system_prompt,
                                 const std::string& user_prompt,
                                 std::string* err = nullptr) = 0;
};

// --- Number Fidelity Validator ----------------------------------------------
// Validates that all numeric claims in LLM-generated prose originate from
// known facts or inputs within tolerance.
class NumberValidator {
public:
    static bool validate(const std::string& text,
                         const std::vector<Fact>& facts,
                         const SummaryInput& in,
                         double rel_tolerance = 0.02,
                         double abs_tolerance = 0.05);

    static std::vector<double> extract_numbers(const std::string& text);
};

// --- LLM Renderer with validation & fallback --------------------------------
class LLMRenderer : public ITextRenderer {
public:
    explicit LLMRenderer(std::shared_ptr<ILLMClient> client = nullptr);

    std::string render_periodic(const std::vector<Fact>& facts,
                                const SummaryInput& in,
                                const SummarizerConfig& cfg) override;

    std::string render_alert(const SpoofAlert& a,
                             const std::vector<Fact>& facts,
                             const SummarizerConfig& cfg) override;

    std::string render_session_report(const std::vector<Fact>& facts,
                                      const SummaryInput& in,
                                      const SummarizerConfig& cfg) override;

    std::string name() const override { return "LLMRenderer"; }

    bool last_used_fallback() const { return last_used_fallback_; }
    void set_client(std::shared_ptr<ILLMClient> client) { client_ = client; }

private:
    std::shared_ptr<ILLMClient> client_;
    TemplateRenderer            fallback_;
    mutable bool                last_used_fallback_ = false;

    std::string prompt_for_facts(const std::vector<Fact>& facts,
                                 const SummaryInput& in,
                                 const SummarizerConfig& cfg,
                                 SummaryType type) const;
};

// --- NL Summarizer Main Class -----------------------------------------------
class NLSummarizer {
public:
    explicit NLSummarizer(SummarizerConfig cfg = SummarizerConfig::default_config(),
                          std::unique_ptr<ITextRenderer> renderer = nullptr);

    // Fact extraction layer (O(size of input), purely deterministic)
    std::vector<Fact> extract_facts(const SummaryInput& in) const;

    // Periodic summary over the input window
    Summary summarize(const SummaryInput& in);

    // Plain-English alert explanation using hedged language
    std::string explain_alert(const SpoofAlert& a);
    std::string explain_alert(const Alert& a);

    // Structured markdown session report
    Summary generate_session_report(const SummaryInput& in);

    const SummarizerConfig& config() const { return cfg_; }
    void set_config(SummarizerConfig cfg) { cfg_ = std::move(cfg); }
    void set_renderer(std::unique_ptr<ITextRenderer> renderer) { renderer_ = std::move(renderer); }

private:
    SummarizerConfig               cfg_;
    std::unique_ptr<ITextRenderer> renderer_;

    void prioritize_facts(std::vector<Fact>& facts) const;
};
