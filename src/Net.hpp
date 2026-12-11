#pragma once
// Tiny TCP layer (Windows / Winsock). Everything is non-blocking and polled
// from the game's main thread, so there are no threads and no locks.
// Kept free of Geode includes on purpose (winsock2.h must not clash with windows.h).

#include <cstdint>
#include <string>
#include <vector>

namespace collab {

using PeerId = int;

struct NetEvent {
    enum class Kind { Connected, Message, Disconnected };
    Kind kind;
    PeerId peer;
    std::string data; // message payload, or error text for Disconnected
};

class Net {
public:
    static Net& get();

    // Start listening for friends. Returns false and fills `err` on failure.
    bool host(uint16_t port, std::string& err);
    // Start connecting to a host. Completion arrives as a Connected/Disconnected event.
    bool connect(std::string const& ip, uint16_t port, std::string& err);
    void close();

    void send(PeerId peer, std::string const& msg);
    void broadcast(std::string const& msg, PeerId except = -1);
    void kick(PeerId peer);
    bool hasPeer(PeerId peer) const;

    // Call every frame. Returns everything that happened since the last call.
    std::vector<NetEvent> poll();

    bool active() const;
    bool isHost() const { return m_isHost; }
    bool connecting() const { return m_connecting; }

    // IPv4 addresses of this PC (Radmin VPN ones start with 26.)
    static std::vector<std::string> localIPv4s();

private:
    struct Peer {
        uintptr_t sock;
        PeerId id;
        std::string in;
        std::string out;
        bool dead = false;
        std::string why;
    };

    bool ensureWinsock(std::string& err);
    void pumpPeer(Peer& p, std::vector<NetEvent>& events);

    bool m_wsaReady = false;
    bool m_isHost = false;
    bool m_connecting = false;
    double m_connectStarted = 0;
    uintptr_t m_listen = ~uintptr_t(0);
    std::vector<Peer> m_peers;
    PeerId m_nextId = 1;
};

} // namespace collab
