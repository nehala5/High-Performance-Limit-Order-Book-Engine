#include "http_server.h"
#include "web_app.h"
#include "json.h"

#include <chrono>
#include <iostream>
#include <string>
#include <thread>

#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
  using socket_t = SOCKET;
  static const socket_t INVALID_SOCK = INVALID_SOCKET;
  static void close_socket(socket_t s) { closesocket(s); }
#else
  #include <arpa/inet.h>
  #include <netinet/in.h>
  #include <sys/socket.h>
  #include <unistd.h>
  using socket_t = int;
  static const socket_t INVALID_SOCK = -1;
  static void close_socket(socket_t s) { ::close(s); }
#endif

static int failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::cerr << "FAIL: " << #cond << " @line " << __LINE__ << "\n"; \
        ++failures; \
    } \
} while (0)

// --- A tiny blocking HTTP client, just enough to drive the server ----------

struct Reply {
    int         status = 0;
    std::string body;
    bool        ok     = false;
};

static Reply http_call(int port, const std::string& method, const std::string& path,
                       const std::string& body = "") {
    Reply out;
    socket_t s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCK) return out;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(static_cast<unsigned short>(port));
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        close_socket(s);
        return out;
    }

    std::string req = method + " " + path + " HTTP/1.1\r\n"
                    + "Host: 127.0.0.1\r\n"
                    + "Connection: close\r\n";
    if (!body.empty()) {
        req += "Content-Type: application/json\r\n";
        req += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    }
    req += "\r\n" + body;

    size_t sent = 0;
    while (sent < req.size()) {
        int n = send(s, req.data() + sent, static_cast<int>(req.size() - sent), 0);
        if (n <= 0) break;
        sent += static_cast<size_t>(n);
    }

    std::string raw;
    char buf[4096];
    for (;;) {
        int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0) break;
        raw.append(buf, static_cast<size_t>(n));
    }
    close_socket(s);

    size_t line_end = raw.find("\r\n");
    if (line_end != std::string::npos) {
        size_t sp = raw.find(' ');
        if (sp != std::string::npos)
            out.status = std::atoi(raw.substr(sp + 1, 3).c_str());
    }
    size_t body_at = raw.find("\r\n\r\n");
    out.body = body_at == std::string::npos ? std::string() : raw.substr(body_at + 4);
    out.ok = true;
    return out;
}

static bool contains(const std::string& hay, const std::string& needle) {
    return hay.find(needle) != std::string::npos;
}

// --- The test --------------------------------------------------------------

int main() {
    // Pick a port the OS is likely to leave alone, and give the server a
    // moment to start listening before the first request.
    const int port = 8137;
    HttpServer server(port);
    register_web_app(server, "TEST", 0.01);

    if (!server.start()) {
        std::cerr << "FAIL: could not bind port " << port << "\n";
        return 1;
    }
    std::thread loop([&server] { server.serve_forever(); });
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    for (int i = 0; i < 50; ++i) {   // wait for the port to accept
        Reply probe = http_call(port, "GET", "/api/state");
        if (probe.ok && probe.status == 200) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    // 1. The dashboard page is served and is the right page.
    {
        Reply r = http_call(port, "GET", "/");
        CHECK(r.status == 200);
        CHECK(contains(r.body, "Live Dashboard"));
        CHECK(contains(r.body, "/api/state"));
        CHECK(contains(r.body, "Adaptive Market Maker"));
        CHECK(contains(r.body, "/api/mm"));
    }

    // 2. A fresh session: empty, valid, sequence zero.
    {
        Reply r = http_call(port, "GET", "/api/state");
        CHECK(r.status == 200);
        bool ok = false;
        json::Value v = json::parse(r.body, &ok);
        CHECK(ok);
        CHECK(v["symbol"].as_string() == "TEST");
        CHECK(v["seq"].as_number() == 0);
        CHECK(v["valid"].as_bool());
        CHECK(v["bids"].arr.empty());
        CHECK(v["asks"].arr.empty());
        CHECK(v["best_bid"].is_null());
    }

    // 3. A resting limit order shows up as the top of book.
    {
        Reply r = http_call(port, "POST", "/api/order",
                            R"({"side":"BUY","type":"LIMIT","price":100.00,"qty":10})");
        CHECK(r.status == 200);
        bool ok = false;
        json::Value v = json::parse(r.body, &ok);
        CHECK(ok);
        CHECK(v["outcomes"].arr.size() == 1);
        CHECK(v["outcomes"].arr[0]["applied"].as_bool());
        CHECK(v["outcomes"].arr[0]["status"].as_string() == "OPEN");
        CHECK(v["state"]["best_bid"].as_number() == 100.0);
        CHECK(v["state"]["bids"].arr.size() == 1);
        CHECK(v["state"]["bids"].arr[0]["qty"].as_number() == 10);
    }

    // 4. A crossing order trades and leaves the remainder resting.
    {
        Reply r = http_call(port, "POST", "/api/order",
                            R"({"side":"SELL","type":"LIMIT","price":100.00,"qty":4})");
        bool ok = false;
        json::Value v = json::parse(r.body, &ok);
        CHECK(ok);
        CHECK(v["outcomes"].arr[0]["filled_qty"].as_number() == 4);
        CHECK(v["outcomes"].arr[0]["status"].as_string() == "FILLED");
        CHECK(v["state"]["bids"].arr[0]["qty"].as_number() == 6);   // 10 - 4
        CHECK(v["state"]["valid"].as_bool());
    }

    // 5. The trade journal agrees.
    {
        Reply r = http_call(port, "GET", "/api/trades");
        bool ok = false;
        json::Value v = json::parse(r.body, &ok);
        CHECK(ok);
        CHECK(v["trades"].arr.size() == 1);
        CHECK(v["trades"].arr[0]["price"].as_number() == 100.0);
        CHECK(v["trades"].arr[0]["qty"].as_number() == 4);
    }

    // 6. The feed path reports parse and validation separately.
    {
        std::string feed =
            "ADD BUY LIMIT oops 1 99\n"           // malformed: touches nothing
            "ADD BUY LIMIT 100.001 5 50\n"        // off tick: engine refusal
            "ADD BUY LIMIT 101.00 5 1000000\n";   // duplicate id: engine refusal
        std::string body = "{\"text\":\"ADD BUY LIMIT oops 1 99\\n"
                           "ADD BUY LIMIT 100.001 5 50\\n"
                           "ADD BUY LIMIT 101.00 5 1000000\\n\"}";
        Reply r = http_call(port, "POST", "/api/feed", body);
        bool ok = false;
        json::Value v = json::parse(r.body, &ok);
        CHECK(ok);
        CHECK(v["outcomes"].arr.size() == 3);
        CHECK(v["outcomes"].arr[0]["parsed"].as_bool() == false);
        CHECK(v["outcomes"].arr[1]["parsed"].as_bool() == true);
        CHECK(v["outcomes"].arr[1]["applied"].as_bool() == false);
        CHECK(v["outcomes"].arr[1]["error"].as_string().find("tick") != std::string::npos);
        CHECK(v["outcomes"].arr[2]["applied"].as_bool() == false);
        CHECK(v["outcomes"].arr[2]["error"].as_string().find("already in use") != std::string::npos);
    }

    // 7. Reconstruction is bit-identical, and the rebuilt book is valid.
    {
        Reply r = http_call(port, "POST", "/api/replay", "{}");
        bool ok = false;
        json::Value v = json::parse(r.body, &ok);
        CHECK(ok);
        CHECK(v["identical"].as_bool());
        CHECK(v["valid"].as_bool());
        CHECK(v["original_seq"].as_number() == v["replayed_seq"].as_number());
    }

    // 8. Microstructure saw the book changes.
    {
        Reply r = http_call(port, "GET", "/api/microstructure");
        bool ok = false;
        json::Value v = json::parse(r.body, &ok);
        CHECK(ok);
        CHECK(v["microstructure"]["observations"].as_number() >= 2);
    }

    // 9. The market maker starts from a two-sided book and exposes its state.
    {
        Reply seed = http_call(port, "POST", "/api/feed",
                               R"({"text":"ADD SELL LIMIT 101.00 50 77\n"})");
        CHECK(seed.status == 200);

        Reply before = http_call(port, "GET", "/api/mm");
        CHECK(before.status == 200);
        bool ok = false;
        json::Value v = json::parse(before.body, &ok);
        CHECK(ok);
        CHECK(v["market_maker"]["running"].as_bool() == false);
        CHECK(v["market_maker"]["killed"].as_bool() == false);

        Reply start = http_call(port, "POST", "/api/mm/start", "{}");
        CHECK(start.status == 200);
        v = json::parse(start.body, &ok);
        CHECK(ok);
        const json::Value& mm = v["market_maker"];
        CHECK(mm["running"].as_bool());
        CHECK(mm["has_bid"].as_bool());
        CHECK(mm["has_ask"].as_bool());
        CHECK(mm["bid"].as_number() < mm["ask"].as_number());
        CHECK(v["state"]["valid"].as_bool());
    }

    // 10. Configuration is validated, then applied without losing the session.
    {
        Reply bad = http_call(port, "POST", "/api/mm/config", R"({"max_inventory":0})");
        CHECK(bad.status == 400);
        bool ok = false;
        json::Value v = json::parse(bad.body, &ok);
        CHECK(ok);
        CHECK(contains(v["error"].as_string(), "max_inventory"));

        Reply good = http_call(port, "POST", "/api/mm/config",
            R"({"base_size":4,"max_quote_size":8,"max_inventory":50,)"
            R"("min_spread_ticks":0.5,"requote_interval_us":250000,)"
            R"("thin_depth_threshold":0,"spoof_response":"REDUCE_SIZE"})");
        CHECK(good.status == 200);
        v = json::parse(good.body, &ok);
        CHECK(ok);
        CHECK(v["market_maker"]["running"].as_bool());
        CHECK(v["market_maker"]["config"]["base_size"].as_number() == 4);
        CHECK(v["market_maker"]["config"]["requote_interval_us"].as_number() == 250000);
        CHECK(v["market_maker"]["config"]["spoof_response"].as_string() == "REDUCE_SIZE");
        CHECK(v["market_maker"]["has_bid"].as_bool());
        CHECK(v["market_maker"]["has_ask"].as_bool());
    }

    // 11. An execution that hits the agent's bid is mirrored into its books.
    {
        Reply state = http_call(port, "GET", "/api/mm");
        bool ok = false;
        json::Value v = json::parse(state.body, &ok);
        CHECK(ok);
        CHECK(v["market_maker"]["has_bid"].as_bool());
        const double bid = v["market_maker"]["bid"].as_number();

        Reply hit = http_call(port, "POST", "/api/order",
            "{\"side\":\"SELL\",\"type\":\"MARKET\",\"qty\":2,\"price\":0}");
        CHECK(hit.status == 200);
        v = json::parse(hit.body, &ok);
        CHECK(ok);
        CHECK(v["outcomes"].arr[0]["filled_qty"].as_number() == 2);
        CHECK(v["outcomes"].arr[0]["trades"].arr[0]["price"].as_number() == bid);

        Reply after = http_call(port, "GET", "/api/mm");
        v = json::parse(after.body, &ok);
        CHECK(ok);
        const json::Value& mm = v["market_maker"];
        CHECK(mm["fill_count"].as_number() >= 1);
        CHECK(mm["inventory"].as_number() > 0);
        CHECK(mm["filled_qty"].as_number() >= 2);
    }

    // 12. Stop withdraws quotes; reset clears the agent's session but keeps
    //     the configured parameters.
    {
        Reply stop = http_call(port, "POST", "/api/mm/stop", "{}");
        CHECK(stop.status == 200);
        bool ok = false;
        json::Value v = json::parse(stop.body, &ok);
        CHECK(ok);
        CHECK(v["market_maker"]["running"].as_bool() == false);
        CHECK(v["market_maker"]["has_bid"].as_bool() == false);
        CHECK(v["market_maker"]["has_ask"].as_bool() == false);

        Reply reset = http_call(port, "POST", "/api/mm/reset", "{}");
        CHECK(reset.status == 200);
        v = json::parse(reset.body, &ok);
        CHECK(ok);
        CHECK(v["market_maker"]["running"].as_bool() == false);
        CHECK(v["market_maker"]["fill_count"].as_number() == 0);
        CHECK(v["market_maker"]["config"]["base_size"].as_number() == 4);
    }

    // 13. Execution Advisor, Smart Order Slicer (submit/pause/resume/cancel),
    //     Scenarios, and NL Summarizer endpoints.
    {
        Reply reg = http_call(port, "GET", "/api/advisor/regime");
        CHECK(reg.status == 200);
        bool ok = false;
        json::Value v = json::parse(reg.body, &ok);
        CHECK(ok);
        CHECK(!v["regime"].as_string().empty());

        Reply est = http_call(port, "POST", "/api/advisor/estimate",
            "{\"side\":\"BUY\",\"qty\":50}");
        CHECK(est.status == 200);
        v = json::parse(est.body, &ok);
        CHECK(ok);
        CHECK(v["requested_qty"].as_number() == 50);

        Reply sub = http_call(port, "POST", "/api/slicer/submit",
            "{\"strategy\":\"TWAP\",\"side\":\"BUY\",\"total_qty\":500,\"slice_qty\":100,\"limit_price\":0,\"interval_ms\":1000}");
        CHECK(sub.status == 200);
        v = json::parse(sub.body, &ok);
        CHECK(ok);
        long long pid = static_cast<long long>(v["parent_id"].as_number());
        CHECK(pid >= 1);

        std::string pid_body = "{\"parent_id\":" + std::to_string(pid) + "}";
        Reply pause_r = http_call(port, "POST", "/api/slicer/pause", pid_body);
        CHECK(pause_r.status == 200);
        v = json::parse(pause_r.body, &ok);
        CHECK(ok);
        CHECK(v["ok"].as_bool() == true);

        Reply resume_r = http_call(port, "POST", "/api/slicer/resume", pid_body);
        CHECK(resume_r.status == 200);
        v = json::parse(resume_r.body, &ok);
        CHECK(ok);
        CHECK(v["ok"].as_bool() == true);

        Reply cancel_r = http_call(port, "POST", "/api/slicer/cancel", pid_body);
        CHECK(cancel_r.status == 200);
        v = json::parse(cancel_r.body, &ok);
        CHECK(ok);
        CHECK(v["ok"].as_bool() == true);

        // Layering attack scenario should trigger anomaly alert + NL explanation
        Reply lay = http_call(port, "POST", "/api/scenario/layering-attack", "{}");
        CHECK(lay.status == 200);

        Reply sum = http_call(port, "GET", "/api/summary?style=Technical");
        CHECK(sum.status == 200);
        v = json::parse(sum.body, &ok);
        CHECK(ok);
        CHECK(!v["text"].as_string().empty());
        CHECK(v["style"].as_string() == "Technical");
        CHECK(v["renderer"].as_string() == "TemplateRenderer");
        CHECK(v["alert_explanations"].arr.size() >= 1);

        Reply rep = http_call(port, "GET", "/api/summary/report?style=Concise");
        CHECK(rep.status == 200);
        v = json::parse(rep.body, &ok);
        CHECK(ok);
        CHECK(contains(v["text"].as_string(), "Session Report"));

        // TIF & STP via Web API
        Reply stp = http_call(port, "POST", "/api/stp", "{\"policy\":\"CANCEL_NEWEST\"}");
        CHECK(stp.status == 200);
        v = json::parse(stp.body, &ok);
        CHECK(ok);
        CHECK(v["policy"].as_string() == "CANCEL_NEWEST");

        Reply rst = http_call(port, "POST", "/api/reset", "{\"symbol\":\"AAPL\",\"tick\":0.01}");
        CHECK(rst.status == 200);
        Reply s1 = http_call(port, "POST", "/api/order",
            "{\"side\":\"SELL\",\"type\":\"LIMIT\",\"price\":100.00,\"qty\":10,\"tif\":\"POST_ONLY\",\"participant_id\":77}");
        CHECK(s1.status == 200);
        Reply b1 = http_call(port, "POST", "/api/order",
            "{\"side\":\"BUY\",\"type\":\"LIMIT\",\"price\":100.00,\"qty\":10,\"tif\":\"POST_ONLY\",\"participant_id\":88}");
        CHECK(b1.status == 200);
        v = json::parse(b1.body, &ok);
        CHECK(ok);
        CHECK(v["outcomes"].arr[0]["applied"].as_bool() == false);

        // Rolling summary window mark, Quote Stuffing scenario, and Feed export
        Reply mark = http_call(port, "POST", "/api/summary/mark", "{}");
        CHECK(mark.status == 200);
        v = json::parse(mark.body, &ok);
        CHECK(ok);
        CHECK(v["ok"].as_bool() == true);

        Reply qs = http_call(port, "POST", "/api/scenario/quote-stuffing", "{}");
        CHECK(qs.status == 200);

        Reply exp = http_call(port, "GET", "/api/export/feed");
        CHECK(exp.status == 200);
        CHECK(contains(exp.body, "ADD BUY LIMIT"));
    }

    // 14. Routing errors are reported, not mishandled.
    {
        Reply miss = http_call(port, "GET", "/api/nope");
        CHECK(miss.status == 404);
        Reply wrong = http_call(port, "GET", "/api/order");
        CHECK(wrong.status == 405);
        Reply wrong_mm = http_call(port, "GET", "/api/mm/start");
        CHECK(wrong_mm.status == 405);
    }

    server.stop();
    loop.join();

    if (failures == 0) {
        std::cout << "all web tests passed\n";
        return 0;
    }
    std::cerr << failures << " web test(s) failed\n";
    return 1;
}
