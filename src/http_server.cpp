#include "http_server.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <iostream>
#include <sstream>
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
  #define SD_BOTH SHUT_RDWR
#endif

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string url_decode(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size()) {
            auto hex = in.substr(i + 1, 2);
            out += static_cast<char>(std::strtol(hex.c_str(), nullptr, 16));
            i += 2;
        } else if (in[i] == '+') {
            out += ' ';
        } else {
            out += in[i];
        }
    }
    return out;
}

const char* status_text(int code) {
    switch (code) {
        case 200: return "OK";
        case 201: return "Created";
        case 204: return "No Content";
        case 400: return "Bad Request";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 413: return "Payload Too Large";
        case 500: return "Internal Server Error";
        default:  return "OK";
    }
}

}  // namespace

std::string HttpRequest::header(const std::string& name) const {
    auto it = headers.find(lower(name));
    return it == headers.end() ? std::string() : it->second;
}

std::string HttpRequest::param(const std::string& name) const {
    size_t start = 0;
    while (start < query.size()) {
        size_t amp = query.find('&', start);
        std::string pair = query.substr(start, amp == std::string::npos ? std::string::npos
                                                                         : amp - start);
        size_t eq = pair.find('=');
        std::string key = eq == std::string::npos ? pair : pair.substr(0, eq);
        if (key == name) {
            return url_decode(eq == std::string::npos ? std::string() : pair.substr(eq + 1));
        }
        if (amp == std::string::npos) break;
        start = amp + 1;
    }
    return {};
}

HttpServer::HttpServer(int port) : port_(port) {}

HttpServer::~HttpServer() {
#ifdef _WIN32
    WSACleanup();
#endif
}

void HttpServer::get(const std::string& path, Handler h) {
    routes_.push_back({"GET", path, std::move(h)});
}

void HttpServer::post(const std::string& path, Handler h) {
    routes_.push_back({"POST", path, std::move(h)});
}

bool HttpServer::start() {
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::cerr << "WSAStartup failed\n";
        return false;
    }
#endif
    socket_t s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCK) {
        std::cerr << "socket() failed\n";
        return false;
    }
    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char*>(&yes), sizeof(yes));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<unsigned short>(port_));

    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        std::cerr << "bind() failed on port " << port_ << "\n";
        close_socket(s);
        return false;
    }
    if (listen(s, 16) != 0) {
        std::cerr << "listen() failed\n";
        close_socket(s);
        return false;
    }
    listen_sock_ = static_cast<uintptr_t>(s);
    running_ = true;
    return true;
}

void HttpServer::serve_forever() {
    const uintptr_t listener = listen_sock_.load();
    if (listener == static_cast<uintptr_t>(~0ULL)) return;
    socket_t s = static_cast<socket_t>(listener);
    while (running_) {
        sockaddr_in client{};
#ifdef _WIN32
        int len = sizeof(client);
#else
        socklen_t len = sizeof(client);
#endif
        socket_t c = accept(s, reinterpret_cast<sockaddr*>(&client), &len);
        if (c == INVALID_SOCK) {
            if (!running_) break;
            continue;
        }
        std::thread([this, c]() { handle_client(static_cast<uintptr_t>(c)); }).detach();
    }
    // Whichever thread gets here first owns the close, so stop() can wake a
    // blocked accept() without risking a double close of a reused handle.
    if (listen_sock_.exchange(static_cast<uintptr_t>(~0ULL)) == listener) {
        close_socket(s);
    }
}

void HttpServer::stop() {
    running_ = false;
    const uintptr_t listener = listen_sock_.exchange(static_cast<uintptr_t>(~0ULL));
    if (listener != static_cast<uintptr_t>(~0ULL)) {
        socket_t s = static_cast<socket_t>(listener);
        shutdown(s, SD_BOTH);
        close_socket(s);
    }
}

void HttpServer::handle_client(uintptr_t client) {
    socket_t c = static_cast<socket_t>(client);
    std::string data;
    char buf[8192];
    size_t header_end = std::string::npos;

    // Read until the end of the header block is in hand.
    while (header_end == std::string::npos) {
        int n = recv(c, buf, sizeof(buf), 0);
        if (n <= 0) { close_socket(c); return; }
        data.append(buf, static_cast<size_t>(n));
        header_end = data.find("\r\n\r\n");
        if (data.size() > 32 * 1024 * 1024) { close_socket(c); return; }
    }

    HttpRequest req;
    std::istringstream hs(data.substr(0, header_end));
    std::string line;

    if (std::getline(hs, line)) {
        std::istringstream rl(trim(line));
        std::string target;
        rl >> req.method >> target;
        size_t q = target.find('?');
        if (q == std::string::npos) {
            req.path = url_decode(target);
        } else {
            req.path = url_decode(target.substr(0, q));
            req.query = target.substr(q + 1);
        }
    }
    while (std::getline(hs, line)) {
        line = trim(line);
        if (line.empty()) continue;
        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        req.headers[lower(line.substr(0, colon))] = trim(line.substr(colon + 1));
    }

    // Body, if the request promised one.
    size_t content_length = 0;
    {
        std::string cl = req.header("content-length");
        if (!cl.empty()) {
            try { content_length = static_cast<size_t>(std::stoull(cl)); } catch (...) {}
        }
    }
    size_t body_start = header_end + 4;
    while (data.size() - body_start < content_length) {
        int n = recv(c, buf, sizeof(buf), 0);
        if (n <= 0) break;
        data.append(buf, static_cast<size_t>(n));
    }
    if (content_length > 0 && data.size() >= body_start) {
        req.body = data.substr(body_start, content_length);
    }

    HttpResponse res;
    dispatch(req, res);
    send_response(c, res.status, res.content_type, res.body);
    shutdown(c, SD_BOTH);
    close_socket(c);
}

void HttpServer::dispatch(const HttpRequest& req, HttpResponse& res) {
    bool path_exists = false;
    for (const auto& r : routes_) {
        if (r.path != req.path) continue;
        path_exists = true;
        if (r.method == req.method) {
            try {
                r.handler(req, res);
            } catch (const std::exception& e) {
                res.status = 500;
                res.json(std::string("{\"error\":\"") + e.what() + "\"}");
            }
            return;
        }
    }
    res.status = path_exists ? 405 : 404;
    res.json(path_exists ? "{\"error\":\"method not allowed\"}"
                         : "{\"error\":\"not found\"}");
}

void HttpServer::send_response(uintptr_t client, int status, const std::string& content_type,
                               const std::string& body) {
    socket_t c = static_cast<socket_t>(client);
    std::ostringstream os;
    os << "HTTP/1.1 " << status << " " << status_text(status) << "\r\n"
       << "Content-Type: " << content_type << "\r\n"
       << "Content-Length: " << body.size() << "\r\n"
       << "Access-Control-Allow-Origin: *\r\n"
       << "Cache-Control: no-store\r\n"
       << "Connection: close\r\n\r\n";
    std::string head = os.str();
    std::string out = head + body;

    size_t sent = 0;
    while (sent < out.size()) {
        int n = send(c, out.data() + sent, static_cast<int>(out.size() - sent), 0);
        if (n <= 0) break;
        sent += static_cast<size_t>(n);
    }
}
