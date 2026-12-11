#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")

#include "Net.hpp"
#include <algorithm>
#include <chrono>

using namespace collab;

static constexpr uint32_t MAX_FRAME = 128u * 1024u * 1024u; // 128 MB, way more than any level
static constexpr double CONNECT_TIMEOUT = 8.0;

static double nowSeconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

static void setNonBlocking(SOCKET s) {
    u_long mode = 1;
    ioctlsocket(s, FIONBIO, &mode);
}

static void setNoDelay(SOCKET s) {
    BOOL yes = TRUE;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<char const*>(&yes), sizeof(yes));
}

static std::string wsaErrorText(int code) {
    switch (code) {
        case WSAEADDRINUSE: return "That port is already being used by another program.";
        case WSAECONNREFUSED: return "Your friend isn't hosting right now (connection refused).";
        case WSAETIMEDOUT: return "Timed out. Check the IP and that you're both in the same Radmin network.";
        case WSAEHOSTUNREACH:
        case WSAENETUNREACH: return "Can't reach that IP. Is Radmin VPN connected?";
        case WSAECONNRESET: return "The connection was closed by the other side.";
        default: return "Network error " + std::to_string(code);
    }
}

Net& Net::get() {
    static Net inst;
    return inst;
}

bool Net::ensureWinsock(std::string& err) {
    if (m_wsaReady) return true;
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        err = "Couldn't start Windows networking.";
        return false;
    }
    m_wsaReady = true;
    return true;
}

bool Net::active() const {
    return m_listen != INVALID_SOCKET || !m_peers.empty();
}

bool Net::host(uint16_t port, std::string& err) {
    close();
    if (!ensureWinsock(err)) return false;

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        err = wsaErrorText(WSAGetLastError());
        return false;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);
    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
        listen(s, 8) == SOCKET_ERROR) {
        err = wsaErrorText(WSAGetLastError());
        closesocket(s);
        return false;
    }
    setNonBlocking(s);
    m_listen = s;
    m_isHost = true;
    return true;
}

bool Net::connect(std::string const& ip, uint16_t port, std::string& err) {
    close();
    if (!ensureWinsock(err)) return false;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) {
        err = "That doesn't look like an IP address. It should look like 26.123.45.67";
        return false;
    }
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        err = wsaErrorText(WSAGetLastError());
        return false;
    }
    setNonBlocking(s);
    setNoDelay(s);
    if (::connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        int code = WSAGetLastError();
        if (code != WSAEWOULDBLOCK) {
            err = wsaErrorText(code);
            closesocket(s);
            return false;
        }
    }
    m_isHost = false;
    m_connecting = true;
    m_connectStarted = nowSeconds();
    m_peers.push_back(Peer{ static_cast<uintptr_t>(s), 0 });
    return true;
}

void Net::close() {
    for (auto& p : m_peers) closesocket(static_cast<SOCKET>(p.sock));
    m_peers.clear();
    if (m_listen != INVALID_SOCKET) closesocket(static_cast<SOCKET>(m_listen));
    m_listen = INVALID_SOCKET;
    m_isHost = false;
    m_connecting = false;
}

static std::string frame(std::string const& msg) {
    uint32_t len = static_cast<uint32_t>(msg.size());
    std::string out;
    out.reserve(4 + msg.size());
    for (int i = 0; i < 4; i++) out.push_back(static_cast<char>((len >> (8 * i)) & 0xFF));
    out += msg;
    return out;
}

void Net::send(PeerId peer, std::string const& msg) {
    for (auto& p : m_peers) {
        if (p.id == peer && !p.dead) p.out += frame(msg);
    }
}

void Net::broadcast(std::string const& msg, PeerId except) {
    auto f = frame(msg);
    for (auto& p : m_peers) {
        if (p.id != except && !p.dead) p.out += f;
    }
}

bool Net::hasPeer(PeerId peer) const {
    for (auto const& p : m_peers) {
        if (p.id == peer && !p.dead) return true;
    }
    return false;
}

void Net::kick(PeerId peer) {
    for (auto& p : m_peers) {
        if (p.id == peer) {
            p.dead = true;
            p.why = "kicked";
        }
    }
}

void Net::pumpPeer(Peer& p, std::vector<NetEvent>& events) {
    SOCKET s = static_cast<SOCKET>(p.sock);

    // send as much as the OS will take
    while (!p.out.empty() && !p.dead) {
        int chunk = static_cast<int>(std::min<size_t>(p.out.size(), 1 << 20));
        int sent = ::send(s, p.out.data(), chunk, 0);
        if (sent == SOCKET_ERROR) {
            int code = WSAGetLastError();
            if (code != WSAEWOULDBLOCK) {
                p.dead = true;
                p.why = wsaErrorText(code);
            }
            break;
        }
        p.out.erase(0, static_cast<size_t>(sent));
    }

    // read everything available
    char buf[64 * 1024];
    while (!p.dead) {
        int got = recv(s, buf, sizeof(buf), 0);
        if (got > 0) {
            p.in.append(buf, static_cast<size_t>(got));
            continue;
        }
        if (got == 0) {
            p.dead = true;
            p.why = "disconnected";
            break;
        }
        int code = WSAGetLastError();
        if (code != WSAEWOULDBLOCK) {
            p.dead = true;
            p.why = wsaErrorText(code);
        }
        break;
    }

    // split into frames
    size_t pos = 0;
    while (p.in.size() - pos >= 4) {
        uint32_t len = 0;
        for (int i = 0; i < 4; i++) {
            len |= static_cast<uint32_t>(static_cast<unsigned char>(p.in[pos + i])) << (8 * i);
        }
        if (len > MAX_FRAME) {
            p.dead = true;
            p.why = "bad data received";
            break;
        }
        if (p.in.size() - pos - 4 < len) break;
        events.push_back({ NetEvent::Kind::Message, p.id, p.in.substr(pos + 4, len) });
        pos += 4 + len;
    }
    if (pos) p.in.erase(0, pos);
}

std::vector<NetEvent> Net::poll() {
    std::vector<NetEvent> events;

    // client: wait for the connection to finish
    if (m_connecting && !m_peers.empty()) {
        SOCKET s = static_cast<SOCKET>(m_peers[0].sock);
        fd_set wr, ex;
        FD_ZERO(&wr);
        FD_ZERO(&ex);
        FD_SET(s, &wr);
        FD_SET(s, &ex);
        timeval tv{ 0, 0 };
        int r = select(0, nullptr, &wr, &ex, &tv);
        if (r > 0 && FD_ISSET(s, &ex)) {
            int code = 0;
            int len = sizeof(code);
            getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&code), &len);
            std::string why = wsaErrorText(code ? code : WSAECONNREFUSED);
            close();
            events.push_back({ NetEvent::Kind::Disconnected, 0, why });
            return events;
        }
        if (r > 0 && FD_ISSET(s, &wr)) {
            m_connecting = false;
            events.push_back({ NetEvent::Kind::Connected, 0, "" });
        }
        else if (nowSeconds() - m_connectStarted > CONNECT_TIMEOUT) {
            close();
            events.push_back({ NetEvent::Kind::Disconnected, 0, wsaErrorText(WSAETIMEDOUT) });
            return events;
        }
        else {
            return events;
        }
    }

    // host: accept new friends
    if (m_listen != INVALID_SOCKET) {
        while (true) {
            SOCKET c = accept(static_cast<SOCKET>(m_listen), nullptr, nullptr);
            if (c == INVALID_SOCKET) break;
            setNonBlocking(c);
            setNoDelay(c);
            PeerId id = m_nextId++;
            m_peers.push_back(Peer{ static_cast<uintptr_t>(c), id });
            events.push_back({ NetEvent::Kind::Connected, id, "" });
        }
    }

    for (auto& p : m_peers) pumpPeer(p, events);

    for (auto it = m_peers.begin(); it != m_peers.end();) {
        if (it->dead) {
            // flush whatever we still can (e.g. a "reject" message) before closing
            if (!it->out.empty()) ::send(static_cast<SOCKET>(it->sock), it->out.data(), static_cast<int>(it->out.size()), 0);
            closesocket(static_cast<SOCKET>(it->sock));
            events.push_back({ NetEvent::Kind::Disconnected, it->id, it->why });
            it = m_peers.erase(it);
        }
        else {
            ++it;
        }
    }
    return events;
}

std::vector<std::string> Net::localIPv4s() {
    std::vector<std::string> out;
    std::string err;
    if (!get().ensureWinsock(err)) return out;

    char name[256];
    if (gethostname(name, sizeof(name)) != 0) return out;
    addrinfo hints{};
    hints.ai_family = AF_INET;
    addrinfo* res = nullptr;
    if (getaddrinfo(name, nullptr, &hints, &res) != 0) return out;
    for (auto* a = res; a; a = a->ai_next) {
        char ip[INET_ADDRSTRLEN];
        auto* sin = reinterpret_cast<sockaddr_in*>(a->ai_addr);
        if (inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof(ip))) out.emplace_back(ip);
    }
    freeaddrinfo(res);
    return out;
}
