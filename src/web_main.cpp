#include "http_server.h"
#include "web_app.h"

#include <cstdlib>
#include <iostream>
#include <string>

// The browser front-end for the matching engine. It hosts the dashboard on a
// loopback-friendly port and exposes the book, pipeline, microstructure and
// anomaly layers over a small JSON API.
//
//   webapp [--port N] [--symbol NAME] [--tick SIZE]
//
// Defaults: port 8080, symbol AAPL, tick 0.01.
int main(int argc, char** argv) {
    int         port   = 8080;
    std::string symbol = "AAPL";
    double      tick   = 0.01;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        auto next = [&](const char* fallback) -> std::string {
            return (i + 1 < argc) ? argv[++i] : fallback;
        };
        if (arg == "--port")        port   = std::atoi(next("8080").c_str());
        else if (arg == "--symbol") symbol = next("AAPL");
        else if (arg == "--tick")   tick   = std::atof(next("0.01").c_str());
        else if (arg == "--help" || arg == "-h") {
            std::cout << "usage: webapp [--port N] [--symbol NAME] [--tick SIZE]\n";
            return 0;
        }
    }

    HttpServer server(port);
    register_web_app(server, symbol, tick);

    if (!server.start()) {
        std::cerr << "failed to start server on port " << port << "\n";
        return 1;
    }

    std::cout << "Limit Order Book web UI\n"
              << "  symbol : " << symbol << "\n"
              << "  tick   : " << tick << "\n"
              << "  url    : http://localhost:" << port << "\n\n"
              << "Press Ctrl+C to stop.\n"
              << std::flush;

    server.serve_forever();
    return 0;
}
