#include "nl_summarizer.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <iostream>
#include <random>
#include <string>
#include <vector>

static int failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::cerr << "FAIL: " << #cond << " @line " << __LINE__ << "\n"; \
        ++failures; \
    } \
} while (0)

#define CHECK_EQUAL(a, b) do { \
    if ((a) != (b)) { \
        std::cerr << "FAIL: " << #a << " (" << (a) << ") != " << #b << " (" << (b) << ") @line " << __LINE__ << "\n"; \
        ++failures; \
    } \
} while (0)

// --- Mock LLM Client for testing ---------------------------------------------
class MockLLMClient : public ILLMClient {
public:
    std::string response_to_return;
    bool should_fail = false;

    std::string complete(const std::string& /*system_prompt*/,
                         const std::string& /*user_prompt*/,
                         std::string* err = nullptr) override {
        if (should_fail) {
            if (err) *err = "Simulated API timeout";
            return "";
        }
        return response_to_return;
    }
};

// --- Test 1: Quiet conditions fact extraction and rendering ------------------
void test_quiet_conditions() {
    SummarizerConfig cfg = SummarizerConfig::default_config();
    NLSummarizer summarizer(cfg);

    SummaryInput in;
    in.symbol = "AAPL";
    in.window = {1000000, 2000000};

    BookStateInput book;
    book.best_bid = 150.00;
    book.best_ask = 150.02;
    book.spread = 0.02;
    book.mid = 150.01;
    book.bid_depth = 1000;
    book.ask_depth = 1000;
    book.total_depth = 2000;
    book.imbalance = 0.0;
    in.book = book;
    in.baseline_spread = 0.02;

    TradeStatsInput trades;
    trades.volume = 500;
    trades.vwap = 150.01;
    trades.high = 150.02;
    trades.low = 150.00;
    trades.trade_count = 10;
    trades.price_change = 0.01;
    trades.price_change_pct = 0.006;
    in.trades = trades;

    auto facts = summarizer.extract_facts(in);
    for (const auto& f : facts) {
        CHECK(f.severity == Severity::Info);
    }

    Summary summary = summarizer.summarize(in);
    CHECK(!summary.text.empty());
    CHECK(summary.text.find("quiet") != std::string::npos);
    CHECK(summary.text.find("150.01") != std::string::npos);
    CHECK(summary.text.find("0.02") != std::string::npos);
}

// --- Test 2: Notable & Critical Fact Extraction & Prioritization -------------
void test_notable_and_critical_facts() {
    SummarizerConfig cfg = SummarizerConfig::default_config();
    cfg.tick_size = 0.01;
    cfg.price_move_notable_ticks = 4.0;
    cfg.price_move_critical_ticks = 10.0;
    cfg.spread_mult_notable = 1.5;
    cfg.spread_mult_critical = 2.5;

    NLSummarizer summarizer(cfg);

    SummaryInput in;
    in.symbol = "TSLA";
    in.window = {1000000, 5000000};

    // 1. Critical Price Move (15 ticks > 10.0 critical threshold)
    TradeStatsInput trades;
    trades.volume = 12000;
    trades.vwap = 200.10;
    trades.high = 200.25;
    trades.low = 199.95;
    trades.trade_count = 45;
    trades.price_change = 0.15; // 15 ticks
    trades.price_change_pct = 0.075;
    in.trades = trades;

    // 2. Critical Spread expansion (0.06 vs baseline 0.02 = 3.0x > 2.5)
    BookStateInput book;
    book.best_bid = 200.00;
    book.best_ask = 200.06;
    book.spread = 0.06;
    book.mid = 200.03;
    book.bid_depth = 5000;
    book.ask_depth = 1000;
    book.total_depth = 6000;
    book.imbalance = 0.666;
    in.book = book;
    in.baseline_spread = 0.02;

    // 3. Notable Liquidity Wall & Void
    LiquiditySignalsInput liq;
    liq.depth_near_mid = 1200.0;
    liq.bid_wall_price = 199.90;
    liq.bid_wall_qty = 3500; // >= 3x avg depth
    liq.ask_void = true;
    in.liquidity = liq;

    // 4. Critical Spoof Alert
    SpoofAlert alert;
    alert.alert_id = 101;
    alert.participant_id = 9;
    alert.side = OrderSide::SELL;
    alert.score = 88.0; // Critical >= 80.0
    alert.pattern_type = "layering";
    alert.evidence_orders = {1001, 1002, 1003};
    alert.cancel_lifetime_ms = 42.5;
    in.alerts.push_back(alert);

    // 5. Critical MM Risk Event
    MarketMakerStatsInput mm;
    mm.participant_id = 7;
    mm.inventory = 65;
    mm.realized_pnl = 120.50;
    mm.unrealized_pnl = -35.00;
    mm.total_pnl = 85.50;
    mm.quote_uptime = 0.98;
    mm.risk_events.push_back("InventoryLimitBreached");
    in.mm = mm;

    auto facts = summarizer.extract_facts(in);
    CHECK(facts.size() >= 6);

    // Verify facts are sorted by severity descending (Critical first)
    int prev_sev = 999;
    for (const auto& f : facts) {
        int s = static_cast<int>(f.severity);
        CHECK(s <= prev_sev);
        prev_sev = s;
    }

    CHECK(facts[0].severity == Severity::Critical);
}

// --- Test 3: Golden Output & Presets (Concise, Detailed, Technical) -----------
void test_style_presets() {
    SummarizerConfig cfg = SummarizerConfig::default_config();

    SummaryInput in;
    in.symbol = "NVDA";
    in.window = {0, 10000000};

    BookStateInput book;
    book.best_bid = 120.00;
    book.best_ask = 120.02;
    book.spread = 0.02;
    book.mid = 120.01;
    book.bid_depth = 2500;
    book.ask_depth = 1500;
    book.total_depth = 4000;
    book.imbalance = 0.25;
    in.book = book;

    TradeStatsInput trades;
    trades.volume = 8000;
    trades.vwap = 120.01;
    trades.high = 120.10;
    trades.low = 119.95;
    trades.trade_count = 32;
    trades.price_change = 0.08;
    trades.price_change_pct = 0.067;
    in.trades = trades;

    // 1. Concise
    cfg.style = SummaryStyle::Concise;
    NLSummarizer s_concise(cfg);
    Summary r_concise = s_concise.summarize(in);
    CHECK(r_concise.text.find("NVDA moved") != std::string::npos);

    // 2. Detailed
    cfg.style = SummaryStyle::Detailed;
    NLSummarizer s_detailed(cfg);
    Summary r_detailed = s_detailed.summarize(in);
    CHECK(r_detailed.text.find("between a low of") != std::string::npos);
    CHECK(r_detailed.text.find("VWAP of") != std::string::npos);

    // 3. Technical
    cfg.style = SummaryStyle::Technical;
    NLSummarizer s_tech(cfg);
    Summary r_tech = s_tech.summarize(in);
    CHECK(r_tech.text.find("displacement") != std::string::npos);
    CHECK(r_tech.text.find("ticks") != std::string::npos);
}

// --- Test 4: Property-Style Number Fidelity Test ------------------------------
void test_number_fidelity_property() {
    std::mt19937_64 rng(42);
    std::uniform_real_distribution<double> price_dist(50.0, 500.0);
    std::uniform_int_distribution<uint64_t> qty_dist(100, 50000);
    std::uniform_real_distribution<double> score_dist(10.0, 95.0);

    SummarizerConfig cfg = SummarizerConfig::default_config();
    NLSummarizer summarizer(cfg);

    for (int iter = 0; iter < 25; ++iter) {
        SummaryInput in;
        in.symbol = "TEST";
        in.window = {0, 10000000};

        double mid = std::round(price_dist(rng) * 100.0) / 100.0;
        double spread = 0.02;
        Quantity b_qty = qty_dist(rng);
        Quantity a_qty = qty_dist(rng);

        BookStateInput b;
        b.mid = mid;
        b.best_bid = mid - spread / 2.0;
        b.best_ask = mid + spread / 2.0;
        b.spread = spread;
        b.bid_depth = b_qty;
        b.ask_depth = a_qty;
        b.total_depth = b_qty + a_qty;
        b.imbalance = static_cast<double>(static_cast<int64_t>(b_qty) - static_cast<int64_t>(a_qty)) / (b_qty + a_qty);
        in.book = b;

        TradeStatsInput t;
        t.volume = qty_dist(rng);
        t.vwap = mid;
        t.high = mid + 0.10;
        t.low = mid - 0.10;
        t.trade_count = 15;
        t.price_change = 0.05;
        t.price_change_pct = 0.05 / mid * 100.0;
        in.trades = t;

        if (iter % 2 == 0) {
            SpoofAlert a;
            a.alert_id = iter + 1;
            a.participant_id = 42;
            a.score = score_dist(rng);
            a.pattern_type = "layering";
            a.cancel_lifetime_ms = 35.0;
            a.evidence_orders = {100, 101};
            in.alerts.push_back(a);
        }

        Summary res = summarizer.summarize(in);
        bool valid = NumberValidator::validate(res.text, res.facts, in);
        CHECK(valid);
    }
}

// --- Test 5: Hedged Alert Wording & Absence of Accusations --------------------
void test_alert_wording() {
    SummarizerConfig cfg = SummarizerConfig::default_config();
    NLSummarizer summarizer(cfg);

    SpoofAlert alert;
    alert.alert_id = 205;
    alert.participant_id = 14;
    alert.side = OrderSide::BUY;
    alert.score = 75.5;
    alert.pattern_type = "rapid cancellation";
    alert.evidence_orders = {501, 502, 503, 504};
    alert.cancel_lifetime_ms = 18.2;
    alert.opposite_trade_id = 888;

    std::string text = summarizer.explain_alert(alert);

    // Required hedged terms
    CHECK(text.find("consistent with") != std::string::npos);
    CHECK(text.find("statistical") != std::string::npos);
    CHECK(text.find("does not constitute proof of intent") != std::string::npos);
    CHECK(text.find("75.5") != std::string::npos);
    CHECK(text.find("18.2") != std::string::npos);
    CHECK(text.find("888") != std::string::npos);

    // Assert strictly neutral tone: NO accusatory language
    CHECK(text.find("fraud") == std::string::npos);
    CHECK(text.find("illegal") == std::string::npos);
    CHECK(text.find("criminal") == std::string::npos);
    CHECK(text.find("manipulator") == std::string::npos);
    CHECK(text.find("guilty") == std::string::npos);
    CHECK(text.find("cheating") == std::string::npos);
}

// --- Test 6: Missing Optional Data Graceful Handling -------------------------
void test_missing_data_graceful() {
    SummarizerConfig cfg = SummarizerConfig::default_config();
    NLSummarizer summarizer(cfg);

    SummaryInput in;
    in.symbol = "EMPTY";
    in.window = {0, 1000};
    // All optional structs nullopt, no alerts

    auto facts = summarizer.extract_facts(in);
    CHECK(facts.empty());

    Summary s = summarizer.summarize(in);
    CHECK(!s.text.empty());
    CHECK(s.text.find("quiet") != std::string::npos);

    Summary report = summarizer.generate_session_report(in);
    CHECK(!report.text.empty());
    CHECK(report.text.find("No trade executions") != std::string::npos);
}

// --- Test 7: LLM Path, Validator Rejection & Fallback -------------------------
void test_llm_path_and_fallback() {
    SummarizerConfig cfg = SummarizerConfig::default_config();

    SummaryInput in;
    in.symbol = "MSFT";
    in.window = {0, 1000000};

    BookStateInput b;
    b.best_bid = 300.00;
    b.best_ask = 300.02;
    b.spread = 0.02;
    b.mid = 300.01;
    b.bid_depth = 1000;
    b.ask_depth = 1000;
    b.total_depth = 2000;
    b.imbalance = 0.0;
    in.book = b;

    TradeStatsInput t;
    t.volume = 5000;
    t.vwap = 300.01;
    t.high = 300.10;
    t.low = 299.90;
    t.trade_count = 20;
    t.price_change = 0.05;
    t.price_change_pct = 0.016;
    in.trades = t;

    auto mock_client = std::make_shared<MockLLMClient>();
    auto llm_renderer = std::make_unique<LLMRenderer>(mock_client);
    LLMRenderer* raw_renderer = llm_renderer.get();

    NLSummarizer summarizer(cfg, std::move(llm_renderer));

    // Case 1: Valid LLM output matching factual numbers
    mock_client->response_to_return =
        "MSFT moved 0.05 during the window, settling at mid 300.01. Total volume was 5,000 units across 20 executions.";
    Summary res1 = summarizer.summarize(in);
    CHECK_EQUAL(res1.text, mock_client->response_to_return);
    CHECK(!raw_renderer->last_used_fallback());

    // Case 2: Hallucinated number injected by LLM ("999999")
    mock_client->response_to_return =
        "MSFT experienced massive surge of 999999 shares, violating actual volume.";
    Summary res2 = summarizer.summarize(in);
    // Should fail validation and fall back to TemplateRenderer!
    CHECK(raw_renderer->last_used_fallback());
    CHECK(res2.text.find("999999") == std::string::npos);
    CHECK(res2.text.find("MSFT") != std::string::npos);

    // Case 3: Network or API failure -> Fallback
    mock_client->should_fail = true;
    Summary res3 = summarizer.summarize(in);
    CHECK(raw_renderer->last_used_fallback());
    CHECK(!res3.text.empty());
}

// --- Test 8: Determinism of TemplateRenderer ---------------------------------
void test_determinism() {
    SummarizerConfig cfg = SummarizerConfig::default_config();
    NLSummarizer summarizer(cfg);

    SummaryInput in;
    in.symbol = "GOOG";
    in.window = {1000, 5000};

    BookStateInput b;
    b.mid = 175.50;
    b.spread = 0.01;
    b.bid_depth = 3000;
    b.ask_depth = 2000;
    b.imbalance = 0.20;
    in.book = b;

    TradeStatsInput t;
    t.volume = 15000;
    t.vwap = 175.52;
    t.high = 175.60;
    t.low = 175.40;
    t.trade_count = 50;
    t.price_change = 0.10;
    t.price_change_pct = 0.057;
    in.trades = t;

    Summary s1 = summarizer.summarize(in);
    Summary s2 = summarizer.summarize(in);

    CHECK_EQUAL(s1.text, s2.text);
    CHECK_EQUAL(s1.facts.size(), s2.facts.size());
    CHECK_EQUAL(s1.to_json(), s2.to_json());
}

// --- Test 9: JSON Audit Serialization ----------------------------------------
void test_json_audit_trail() {
    SummarizerConfig cfg = SummarizerConfig::default_config();
    NLSummarizer summarizer(cfg);

    SummaryInput in;
    in.symbol = "AMZN";
    in.window = {1000, 2000};

    BookStateInput b;
    b.mid = 180.00;
    b.spread = 0.02;
    in.book = b;

    Summary s = summarizer.summarize(in);
    std::string json_str = s.to_json();

    CHECK(!json_str.empty());
    CHECK(json_str.find("\"summary\":") != std::string::npos);
    CHECK(json_str.find("\"facts\":") != std::string::npos);
    CHECK(json_str.find("\"renderer\":") != std::string::npos);
    CHECK(json_str.find("\"style\":") != std::string::npos);
}

// --- Test 10: Session Report Generation ---------------------------------------
void test_session_report() {
    SummarizerConfig cfg = SummarizerConfig::default_config();
    NLSummarizer summarizer(cfg);

    SummaryInput in;
    in.symbol = "SPY";
    in.window = {0, 3600000000ULL}; // 1 hour

    BookStateInput b;
    b.best_bid = 500.00;
    b.best_ask = 500.01;
    b.spread = 0.01;
    b.mid = 500.005;
    b.bid_depth = 50000;
    b.ask_depth = 48000;
    b.imbalance = 0.02;
    in.book = b;

    TradeStatsInput t;
    t.volume = 1200000;
    t.vwap = 500.02;
    t.high = 501.20;
    t.low = 499.50;
    t.trade_count = 8500;
    t.price_change = 0.85;
    t.price_change_pct = 0.17;
    t.buy_volume = 620000;
    t.sell_volume = 580000;
    in.trades = t;

    MarketMakerStatsInput mm;
    mm.participant_id = 1;
    mm.inventory = 120;
    mm.realized_pnl = 4500.00;
    mm.unrealized_pnl = 600.00;
    mm.total_pnl = 5100.00;
    mm.fill_rate = 0.42;
    mm.quote_uptime = 0.995;
    in.mm = mm;

    Summary report = summarizer.generate_session_report(in);
    CHECK(report.text.find("# Market Session Report: SPY") != std::string::npos);
    CHECK(report.text.find("## 1. Overview") != std::string::npos);
    CHECK(report.text.find("## 2. Liquidity & Depth") != std::string::npos);
    CHECK(report.text.find("## 3. Alerts & Surveillance") != std::string::npos);
    CHECK(report.text.find("## 4. Market Maker Performance") != std::string::npos);
    CHECK(report.text.find("## 5. Audit Trail & Extracted Facts") != std::string::npos);
    CHECK(report.text.find("1,200,000") != std::string::npos);
    CHECK(report.text.find("5100.00") != std::string::npos);
}

int main() {
    std::cout << "Running NL Summarizer unit tests...\n";

    test_quiet_conditions();
    test_notable_and_critical_facts();
    test_style_presets();
    test_number_fidelity_property();
    test_alert_wording();
    test_missing_data_graceful();
    test_llm_path_and_fallback();
    test_determinism();
    test_json_audit_trail();
    test_session_report();

    if (failures == 0) {
        std::cout << "All NL Summarizer tests passed successfully!\n";
        return 0;
    } else {
        std::cerr << failures << " test failure(s) detected.\n";
        return 1;
    }
}
