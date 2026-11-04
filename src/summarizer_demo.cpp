#include "nl_summarizer.hpp"
#include "order_book.h"
#include "anomaly.h"
#include "adaptive_market_maker.hpp"

#include <iostream>
#include <iomanip>
#include <vector>

int main() {
    std::cout << "===================================================================\n";
    std::cout << "  High-Performance Limit Order Book - NL Summarizer Demo\n";
    std::cout << "===================================================================\n\n";

    SummarizerConfig cfg = SummarizerConfig::default_config();
    cfg.tick_size = 0.01;
    NLSummarizer summarizer(cfg);

    // -------------------------------------------------------------------------
    // 1. Periodic Summary - Quiet Market Window
    // -------------------------------------------------------------------------
    std::cout << "--- 1. Periodic Market Summary (Quiet Window) ---\n";
    SummaryInput quiet_in;
    quiet_in.symbol = "AAPL";
    quiet_in.window = {0, 5000000}; // 5s

    BookStateInput quiet_book;
    quiet_book.mid = 185.50;
    quiet_book.best_bid = 185.49;
    quiet_book.best_ask = 185.51;
    quiet_book.spread = 0.02;
    quiet_book.bid_depth = 1200;
    quiet_book.ask_depth = 1150;
    quiet_book.total_depth = 2350;
    quiet_book.imbalance = 0.021;
    quiet_in.book = quiet_book;
    quiet_in.baseline_spread = 0.02;

    TradeStatsInput quiet_trades;
    quiet_trades.volume = 400;
    quiet_trades.vwap = 185.50;
    quiet_trades.high = 185.51;
    quiet_trades.low = 185.49;
    quiet_trades.trade_count = 8;
    quiet_trades.price_change = 0.01;
    quiet_trades.price_change_pct = 0.005;
    quiet_in.trades = quiet_trades;

    Summary quiet_summary = summarizer.summarize(quiet_in);
    std::cout << "[Output Text]:\n" << quiet_summary.text << "\n\n";
    std::cout << "[Facts Extracted]: " << quiet_summary.facts.size() << " fact(s)\n";
    for (const auto& f : quiet_summary.facts) {
        std::cout << "  - [" << severity_name(f.severity) << "] " << fact_type_name(f.type)
                  << ": " << f.detail << "\n";
    }
    std::cout << "\n";

    // -------------------------------------------------------------------------
    // 2. Periodic Summary - High Volatility & Liquidity Distortion Window
    // -------------------------------------------------------------------------
    std::cout << "--- 2. Periodic Market Summary (Volatile / Distorted Window) ---\n";
    SummaryInput active_in;
    active_in.symbol = "AAPL";
    active_in.window = {5000000, 10000000};

    BookStateInput active_book;
    active_book.mid = 186.25;
    active_book.best_bid = 186.20;
    active_book.best_ask = 186.30;
    active_book.spread = 0.10; // 5x normal spread
    active_book.bid_depth = 8500;
    active_book.ask_depth = 1200;
    active_book.total_depth = 9700;
    active_book.imbalance = 0.75;
    active_in.book = active_book;
    active_in.baseline_spread = 0.02;

    TradeStatsInput active_trades;
    active_trades.volume = 24500;
    active_trades.vwap = 186.15;
    active_trades.high = 186.40;
    active_trades.low = 185.50;
    active_trades.trade_count = 142;
    active_trades.price_change = 0.75; // 75 ticks
    active_trades.price_change_pct = 0.404;
    active_trades.buy_volume = 19500;
    active_trades.sell_volume = 5000;
    active_in.trades = active_trades;
    active_in.baseline_volume_mean = 5000;
    active_in.baseline_volume_std = 3000;

    LiquiditySignalsInput liq;
    liq.depth_near_mid = 1500;
    liq.bid_wall_price = 186.00;
    liq.bid_wall_qty = 5000;
    liq.ask_void = true;
    active_in.liquidity = liq;

    SpoofAlert alert1;
    alert1.alert_id = 42;
    alert1.participant_id = 9;
    alert1.side = OrderSide::BUY;
    alert1.score = 84.5;
    alert1.pattern_type = "layering";
    alert1.evidence_orders = {101, 102, 103, 104};
    alert1.cancel_lifetime_ms = 38.4;
    active_in.alerts.push_back(alert1);

    MarketMakerStatsInput mm_in;
    mm_in.participant_id = 1;
    mm_in.inventory = 45;
    mm_in.realized_pnl = 840.50;
    mm_in.unrealized_pnl = 125.00;
    mm_in.total_pnl = 965.50;
    mm_in.fill_rate = 0.68;
    mm_in.quote_uptime = 0.99;
    active_in.mm = mm_in;

    // Test across styles
    cfg.style = SummaryStyle::Detailed;
    summarizer.set_config(cfg);
    Summary active_detailed = summarizer.summarize(active_in);
    std::cout << "[Detailed Style]:\n" << active_detailed.text << "\n\n";

    cfg.style = SummaryStyle::Concise;
    summarizer.set_config(cfg);
    Summary active_concise = summarizer.summarize(active_in);
    std::cout << "[Concise Style]:\n" << active_concise.text << "\n\n";

    cfg.style = SummaryStyle::Technical;
    summarizer.set_config(cfg);
    Summary active_technical = summarizer.summarize(active_in);
    std::cout << "[Technical Style]:\n" << active_technical.text << "\n\n";

    // -------------------------------------------------------------------------
    // 3. Alert Explanation (Hedged Plain-English Surveillance)
    // -------------------------------------------------------------------------
    std::cout << "--- 3. Plain-English Alert Explanation ---\n";
    std::string alert_explanation = summarizer.explain_alert(alert1);
    std::cout << alert_explanation << "\n\n";

    // -------------------------------------------------------------------------
    // 4. Session Markdown Report
    // -------------------------------------------------------------------------
    std::cout << "--- 4. Session Report (Markdown) ---\n";
    Summary report = summarizer.generate_session_report(active_in);
    std::cout << report.text << "\n";

    // -------------------------------------------------------------------------
    // 5. JSON Audit Output
    // -------------------------------------------------------------------------
    std::cout << "--- 5. JSON Audit Format (Machine Readable) ---\n";
    std::cout << active_detailed.to_json() << "\n\n";

    std::cout << "Demo completed successfully.\n";
    return 0;
}
