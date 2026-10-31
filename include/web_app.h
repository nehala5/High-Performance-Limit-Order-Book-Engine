#pragma once

#include "http_server.h"

#include <string>

// Wires the dashboard's REST API onto `server`, backed by one live engine
// session (a book plus its pipeline, microstructure analyzer and spoof
// detector). `symbol` and `tick_size` seed the initial book; the client can
// reset it through the API.
void register_web_app(HttpServer& server, std::string symbol, double tick_size);
