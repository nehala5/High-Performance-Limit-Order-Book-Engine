#pragma once

// A tiny blocking HTTP/1.1 server, enough to host the dashboard's JSON API and
// one HTML page. It is deliberately not a framework: exact-path routing, one
// handler per method+path, a thread per connection, and one response per
// request. Winsock on Windows, BSD sockets elsewhere.

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

struct HttpRequest {
    std::string method;
    std::string path;                       // without the query string
    std::string query;                      // the raw part after '?'
    std::string body;
    std::map<std::string, std::string> headers;   // lower-cased keys

    std::string header(const std::string& name) const;
    std::string param(const std::string& name) const;   // from the query string
};

struct HttpResponse {
    int         status = 200;
    std::string content_type = "application/json; charset=utf-8";
    std::string body;

    void json(const std::string& j) { content_type = "application/json; charset=utf-8"; body = j; }
    void html(const std::string& h) { content_type = "text/html; charset=utf-8"; body = h; }
    void text(const std::string& t) { content_type = "text/plain; charset=utf-8"; body = t; }
};

class HttpServer {
public:
    using Handler = std::function<void(const HttpRequest&, HttpResponse&)>;

    explicit HttpServer(int port);
    ~HttpServer();

    void get(const std::string& path, Handler h);
    void post(const std::string& path, Handler h);

    // Binds and listens. Returns false (with a message on stderr) on failure.
    bool start();

    // Blocks, accepting connections until stop() is called.
    void serve_forever();
    void stop();

    int port() const { return port_; }

private:
    struct Route {
        std::string method;
        std::string path;
        Handler     handler;
    };

    void dispatch(const HttpRequest& req, HttpResponse& res);
    void handle_client(uintptr_t client);
    void send_response(uintptr_t client, int status, const std::string& content_type,
                       const std::string& body);

    int          port_;
    std::atomic<uintptr_t> listen_sock_{static_cast<uintptr_t>(~0ULL)};
    std::atomic<bool> running_{false};
    std::vector<Route> routes_;
};
