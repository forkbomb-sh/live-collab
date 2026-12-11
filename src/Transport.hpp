#pragma once
// What Session needs from "the thing that carries messages".
// Implemented by Net (direct TCP / Radmin) and RelayTransport (Cloudflare, room code).
// No Geode includes here so Net.cpp can stay free of the precompiled header.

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

class Transport {
public:
    virtual ~Transport() = default;

    virtual void close() = 0;
    virtual void send(PeerId peer, std::string const& msg) = 0;
    virtual void broadcast(std::string const& msg, PeerId except = -1) = 0;
    virtual void kick(PeerId peer) = 0;
    virtual bool hasPeer(PeerId peer) const = 0;
    // Call every frame. Returns everything that happened since the last call.
    virtual std::vector<NetEvent> poll() = 0;
    virtual bool active() const = 0;
    virtual bool connecting() const = 0;
};

} // namespace collab
