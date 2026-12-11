#pragma once
// Online mode: carries messages through the Cloudflare relay (see /relay).
// Works with plain HTTPS requests: one request that waits for news (long poll)
// and one that sends. No ports to open, no VPN.

#include "Transport.hpp"

#include <set>
#include <string>
#include <vector>

namespace collab {

class RelayTransport : public Transport {
public:
    static RelayTransport& get();

    // Create a room. Finishes with Connected(0) (see code()) or Disconnected(0, reason).
    void startHost(std::string const& baseUrl, std::string const& name);
    // Join an existing room. Finishes with Connected(0) or Disconnected(0, reason).
    void startJoin(std::string const& baseUrl, std::string const& code, std::string const& name);

    std::string const& code() const { return m_code; }

    void close() override;
    void send(PeerId peer, std::string const& msg) override;
    void broadcast(std::string const& msg, PeerId except = -1) override;
    void kick(PeerId peer) override;
    bool hasPeer(PeerId peer) const override;
    std::vector<NetEvent> poll() override;
    bool active() const override { return m_mode != Mode::None; }
    bool connecting() const override { return m_mode != Mode::None && !m_joined; }

    static std::string randomCode();

private:
    enum class Mode { None, Host, Client };

    void beginSetup();
    void onSetup(int httpCode, std::string const& body);
    void startPoll();
    void onPoll(int httpCode, std::string const& body);
    void flush();
    void enqueue(std::string const& to, int except, std::string const& msg);
    void fail(PeerId peer, std::string const& why);

    Mode m_mode = Mode::None;
    std::string m_base, m_code, m_name, m_token;
    int m_id = 0;
    bool m_joined = false;
    unsigned m_gen = 0; // bumped on close(), so late replies from old sessions are ignored
    int m_codeTries = 0;

    long long m_lastSeq = 0;
    int m_pollFailures = 0;
    double m_pollNotBefore = 0;
    int m_sendFailures = 0;
    double m_sendNotBefore = 0;

    std::vector<std::string> m_out; // JSON objects waiting to be sent
    std::string m_inFlight;         // JSON array being sent right now ("" = nothing)
    std::set<PeerId> m_peers;       // host only: friends in the room
    std::set<PeerId> m_kicked;
    std::vector<NetEvent> m_events;

    struct Tasks;
    Tasks* m_tasks = nullptr;
};

} // namespace collab
