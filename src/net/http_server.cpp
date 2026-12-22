#include "net/http_server.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "store/media_store.h"

namespace qc {
namespace {

void sendAll(int fd, const std::string& s) {
    size_t off = 0;
    while (off < s.size()) {
        const ssize_t n = ::send(fd, s.data() + off, s.size() - off, MSG_NOSIGNAL);
        if (n <= 0) return;
        off += static_cast<size_t>(n);
    }
}

std::string urlDecode(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size()) {
            out.push_back(static_cast<char>(std::stoi(in.substr(i + 1, 2), nullptr, 16)));
            i += 2;
        } else if (in[i] == '+') {
            out.push_back(' ');
        } else {
            out.push_back(in[i]);
        }
    }
    return out;
}

std::string urlEncode(const std::string& in) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : in) {
        if (isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0xF]);
        }
    }
    return out;
}

std::string httpResponse(const std::string& body, const std::string& type) {
    std::ostringstream os;
    os << "HTTP/1.1 200 OK\r\nContent-Type: " << type << "\r\nContent-Length: " << body.size()
       << "\r\nConnection: close\r\n\r\n"
       << body;
    return os.str();
}

}  // namespace

bool HttpServer::start(int port, MediaStore* store, std::function<void()> onShutter, std::string& err) {
    store_ = store;
    shutter_ = std::move(onShutter);

    listenFd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listenFd_ < 0) {
        err = "socket 创建失败";
        return false;
    }
    int one = 1;
    setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(static_cast<uint16_t>(port));

    if (::bind(listenFd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        err = "绑定端口 " + std::to_string(port) + " 失败";
        ::close(listenFd_);
        listenFd_ = -1;
        return false;
    }
    if (::listen(listenFd_, 8) < 0) {
        err = "listen 失败";
        ::close(listenFd_);
        listenFd_ = -1;
        return false;
    }
    run_.store(true);
    th_ = std::thread([this] { loop(); });
    return true;
}

void HttpServer::stop() {
    run_.store(false);
    if (listenFd_ >= 0) {
        ::shutdown(listenFd_, SHUT_RDWR);
        ::close(listenFd_);
        listenFd_ = -1;
    }
    if (th_.joinable()) th_.join();
}

void HttpServer::loop() {
    while (run_.load()) {
        sockaddr_in peer{};
        socklen_t len = sizeof(peer);
        const int fd = ::accept(listenFd_, reinterpret_cast<sockaddr*>(&peer), &len);
        if (fd < 0) {
            if (!run_.load()) break;
            usleep(20000);
            continue;
        }
        handle(fd);
        ::close(fd);
    }
}

void HttpServer::handle(int fd) {
    char buf[4096] = {0};
    const ssize_t n = ::recv(fd, buf, sizeof(buf) - 1, 0);
    if (n <= 0) return;

    std::istringstream req(buf);
    std::string method, target, version;
    req >> method >> target >> version;
    if (method != "GET") {
        sendAll(fd, "HTTP/1.1 405 Method Not Allowed\r\nContent-Length: 0\r\n\r\n");
        return;
    }

    std::string path = target;
    std::string query;
    const auto qpos = target.find('?');
    if (qpos != std::string::npos) {
        path = target.substr(0, qpos);
        query = target.substr(qpos + 1);
    }

    if (path == "/" || path == "/index.html") {
        std::ostringstream html;
        html << "<!doctype html><meta charset=utf-8><title>Quiddre Camera</title>"
             << "<style>body{font-family:sans-serif;background:#0b0f14;color:#eee;margin:16px}"
             << "a{color:#16c79a;text-decoration:none;display:block;padding:8px 0;border-bottom:1px solid #222}"
             << ".bar{margin-bottom:16px}</style>"
             << "<h3>Quiddre Camera</h3><div class=bar>"
             << "<a href=\"/shutter\" style=\"display:inline-block;background:#16c79a;color:#04120e;"
             << "padding:10px 18px;border-radius:8px\">按一下快门</a></div>";
        if (store_) {
            for (auto& p : store_->list(200)) {
                const std::string rel = p.path.substr(store_->root().size() + 1);
                html << "<a href=\"/photo?p=" << urlEncode(rel) << "\">" << p.name << "</a>";
            }
        }
        sendAll(fd, httpResponse(html.str(), "text/html; charset=utf-8"));
        return;
    }

    if (path == "/api/list") {
        std::ostringstream js;
        js << "[";
        if (store_) {
            bool first = true;
            for (auto& p : store_->list(200)) {
                if (!first) js << ",";
                first = false;
                js << "{\"name\":\"" << p.name << "\",\"path\":\""
                   << p.path.substr(store_->root().size() + 1) << "\"}";
            }
        }
        js << "]";
        sendAll(fd, httpResponse(js.str(), "application/json"));
        return;
    }

    if (path == "/shutter") {
        if (shutter_) shutter_();
        sendAll(fd, httpResponse("{\"ok\":true}", "application/json"));
        return;
    }

    if (path == "/photo") {
        std::string rel;
        const auto pp = query.find("p=");
        if (pp != std::string::npos) rel = urlDecode(query.substr(pp + 2));
        if (store_ && !rel.empty() && rel.find("..") == std::string::npos) {
            std::ifstream f(store_->root() + "/" + rel, std::ios::binary);
            if (f) {
                std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
                sendAll(fd, httpResponse(data, "image/jpeg"));
                return;
            }
        }
        sendAll(fd, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n");
        return;
    }

    sendAll(fd, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n");
}

}  // namespace qc
