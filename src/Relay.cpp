#include "Relay.hpp"

#include <Geode/Geode.hpp>
#include <Geode/utils/web.hpp>

#include <chrono>
#include <random>

using namespace geode::prelude;
using namespace collab;

namespace {
double nowSeconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}
constexpr int POLL_TIMEOUT_SECS = 35; // the relay answers after 20s at the latest
constexpr int MAX_FAILURES = 6;
} // namespace

struct RelayTransport::Tasks {
    async::TaskHolder<web::WebResponse> setup, poll, send;
};

RelayTransport& RelayTransport::get() {
    static RelayTransport inst;
    return inst;
}

std::string RelayTransport::randomCode() {
    // no 0/O/1/I/L so it's easy to read out loud
    static const char alphabet[] = "ABCDEFGHJKMNPQRSTUVWXYZ23456789";
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<size_t> dist(0, sizeof(alphabet) - 2);
    std::string out;
    for (int i = 0; i < 6; i++) out.push_back(alphabet[dist(gen)]);
    return out;
}

void RelayTransport::startHost(std::string const& baseUrl, std::string const& name) {
    close();
    m_mode = Mode::Host;
    m_base = baseUrl;
    m_name = name;
    m_code = randomCode();
    m_codeTries = 0;
    beginSetup();
}

void RelayTransport::startJoin(std::string const& baseUrl, std::string const& code, std::string const& name) {
    close();
    m_mode = Mode::Client;
    m_base = baseUrl;
    m_name = name;
    m_code = code;
    for (auto& c : m_code) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    beginSetup();
}

void RelayTransport::beginSetup() {
    if (!m_tasks) m_tasks = new Tasks();
    auto gen = m_gen;
    auto req = web::WebRequest();
    req.userAgent("GDLiveCollab/1");
    req.timeout(asp::Duration::fromSecs(15));
    req.param("name", m_name);
    auto url = m_base + "/r/" + m_code + (m_mode == Mode::Host ? "/create" : "/join");
    m_tasks->setup.spawn(req.get(url), [this, gen](web::WebResponse res) {
        if (gen != m_gen) return;
        std::string body = res.string().unwrapOr("");
        this->onSetup(res.code(), body);
    });
}

void RelayTransport::onSetup(int httpCode, std::string const& body) {
    if (httpCode == 409 && m_mode == Mode::Host && ++m_codeTries < 5) {
        m_code = randomCode(); // that code is taken, try another one
        this->beginSetup();
        return;
    }
    if (httpCode != 200) {
        std::string why;
        if (httpCode == 404 && m_mode == Mode::Client) why = "No room with that code. Check the code, and that your friend is still hosting.";
        else if (httpCode == 403) why = "That room is full.";
        else if (httpCode <= 0) why = "Couldn't reach the relay. Check the name and your internet.";
        else if (httpCode == 404) why = "Relay not found. Check the Cloudflare name.";
        else why = "The relay said no (error " + std::to_string(httpCode) + ").";
        auto mode = m_mode;
        this->close();
        (void)mode;
        m_events.push_back({ NetEvent::Kind::Disconnected, 0, why });
        return;
    }
    auto parsed = matjson::Value::parse(body);
    if (!parsed || !parsed.unwrap().contains("token")) {
        this->close();
        m_events.push_back({ NetEvent::Kind::Disconnected, 0, "The relay sent something unexpected. Is the relay up to date?" });
        return;
    }
    auto json = parsed.unwrap();
    m_id = static_cast<int>(json["id"].asInt().unwrapOr(0));
    m_token = json["token"].asString().unwrapOr("");
    m_joined = true;
    m_lastSeq = 0;
    m_pollFailures = 0;
    m_sendFailures = 0;
    m_events.push_back({ NetEvent::Kind::Connected, 0, "" });
    this->startPoll();
}

void RelayTransport::startPoll() {
    if (!m_joined || !m_tasks || m_tasks->poll.isPending()) return;
    auto gen = m_gen;
    auto req = web::WebRequest();
    req.userAgent("GDLiveCollab/1");
    req.timeout(asp::Duration::fromSecs(POLL_TIMEOUT_SECS));
    req.param("id", m_id);
    req.param("t", m_token);
    req.param("after", m_lastSeq);
    m_tasks->poll.spawn(req.get(m_base + "/r/" + m_code + "/poll"), [this, gen](web::WebResponse res) {
        if (gen != m_gen) return;
        std::string body = res.string().unwrapOr("");
        this->onPoll(res.code(), body);
    });
}

void RelayTransport::fail(PeerId peer, std::string const& why) {
    this->close();
    m_events.push_back({ NetEvent::Kind::Disconnected, peer, why });
}

void RelayTransport::onPoll(int httpCode, std::string const& body) {
    if (httpCode == 410) {
        this->fail(0, "The room was closed.");
        return;
    }
    if (httpCode != 200) {
        if (++m_pollFailures >= MAX_FAILURES) {
            this->fail(0, "Lost connection to the relay.");
            return;
        }
        m_pollNotBefore = nowSeconds() + 0.5 * m_pollFailures; // back off a little
        return;
    }
    auto parsed = matjson::Value::parse(body);
    if (!parsed) {
        if (++m_pollFailures >= MAX_FAILURES) {
            this->fail(0, "Lost connection to the relay.");
            return;
        }
        m_pollNotBefore = nowSeconds() + 0.5 * m_pollFailures; // back off a little
        return;
    }
    m_pollFailures = 0;
    auto json = parsed.unwrap();

    if (json.contains("msgs") && json["msgs"].isArray()) {
        for (auto& m : json["msgs"].asArray().unwrap()) {
            m_lastSeq = std::max<long long>(m_lastSeq, m["s"].asInt().unwrapOr(0));
            int from = static_cast<int>(m["f"].asInt().unwrapOr(0));
            auto kind = m["k"].asString().unwrapOr("m");
            auto data = m["d"].asString().unwrapOr("");
            if (kind == "join") {
                m_peers.insert(from);
                m_events.push_back({ NetEvent::Kind::Connected, from, data });
            }
            else if (kind == "leave") {
                m_peers.erase(from);
                m_kicked.erase(from);
                m_events.push_back({ NetEvent::Kind::Disconnected, from, "left" });
            }
            else if (!m_kicked.count(from)) {
                m_events.push_back({ NetEvent::Kind::Message, from, data });
            }
        }
    }
    if (json.contains("closed") && json["closed"].asBool().unwrapOr(false)) {
        this->fail(0, m_mode == Mode::Client ? "The host closed the room." : "The room was closed.");
        return;
    }
    this->startPoll(); // ask again right away, so news arrives the moment it exists
}

void RelayTransport::enqueue(std::string const& to, int except, std::string const& msg) {
    if (!m_joined) return;
    auto obj = matjson::Value::object();
    if (m_mode == Mode::Host) {
        if (to == "*") {
            obj["to"] = "*";
            obj["x"] = except;
        }
        else {
            obj["to"] = std::atoi(to.c_str());
        }
    }
    else {
        obj["to"] = 0;
    }
    obj["d"] = msg;
    m_out.push_back(obj.dump(matjson::NO_INDENTATION));
    this->flush();
}

void RelayTransport::send(PeerId peer, std::string const& msg) {
    if (m_mode == Mode::Host && m_kicked.count(peer)) return;
    this->enqueue(std::to_string(peer), -1, msg);
}

void RelayTransport::broadcast(std::string const& msg, PeerId except) {
    this->enqueue("*", except, msg);
}

void RelayTransport::kick(PeerId peer) {
    // the relay can't remove someone, so we just stop listening to them
    if (m_mode != Mode::Host || !m_peers.count(peer)) return;
    m_kicked.insert(peer);
    this->flush();
    m_events.push_back({ NetEvent::Kind::Disconnected, peer, "kicked" });
}

bool RelayTransport::hasPeer(PeerId peer) const {
    if (m_mode == Mode::Client) return m_joined && peer == 0;
    return m_peers.count(peer) && !m_kicked.count(peer);
}

void RelayTransport::flush() {
    if (!m_joined || !m_tasks || m_tasks->send.isPending()) return;
    if (m_inFlight.empty()) {
        if (m_out.empty()) return;
        std::string body = "[";
        for (size_t i = 0; i < m_out.size(); i++) {
            if (i) body += ',';
            body += m_out[i];
        }
        body += "]";
        m_out.clear();
        m_inFlight = std::move(body);
    }
    auto gen = m_gen;
    auto req = web::WebRequest();
    req.userAgent("GDLiveCollab/1");
    req.timeout(asp::Duration::fromSecs(30));
    req.header("content-type", "application/json");
    req.bodyString(m_inFlight);
    req.param("id", m_id);
    req.param("t", m_token);
    m_tasks->send.spawn(req.post(m_base + "/r/" + m_code + "/send"), [this, gen](web::WebResponse res) {
        if (gen != m_gen) return;
        if (res.code() == 200) {
            m_inFlight.clear();
            m_sendFailures = 0;
            this->flush(); // anything that piled up meanwhile goes out as one batch
        }
        else if (res.code() == 410) {
            this->fail(0, "The room was closed.");
        }
        else if (++m_sendFailures >= 4) {
            this->fail(0, "Lost connection to the relay.");
        }
        else {
            m_sendNotBefore = nowSeconds() + 0.3 * m_sendFailures; // retried from poll()
        }
    });
}

std::vector<NetEvent> RelayTransport::poll() {
    if (m_joined) {
        double now = nowSeconds();
        if (now >= m_pollNotBefore) this->startPoll();
        if (!m_inFlight.empty() && now >= m_sendNotBefore) this->flush();
    }
    std::vector<NetEvent> out;
    out.swap(m_events);
    return out;
}

void RelayTransport::close() {
    bool wasJoined = m_joined;
    auto base = m_base;
    auto code = m_code;
    auto id = m_id;
    auto token = m_token;

    m_gen++;
    if (m_tasks) {
        m_tasks->setup.cancel();
        m_tasks->poll.cancel();
        m_tasks->send.cancel();
    }
    m_mode = Mode::None;
    m_joined = false;
    m_out.clear();
    m_inFlight.clear();
    m_peers.clear();
    m_kicked.clear();
    m_lastSeq = 0;
    m_pollFailures = 0;
    m_sendFailures = 0;
    m_pollNotBefore = 0;
    m_sendNotBefore = 0;

    if (wasJoined) {
        // tell the relay we're gone (best effort, nobody waits for it)
        auto req = web::WebRequest();
        req.userAgent("GDLiveCollab/1");
        req.timeout(asp::Duration::fromSecs(8));
        req.param("id", id);
        req.param("t", token);
        async::spawn(req.get(base + "/r/" + code + "/leave"), [](web::WebResponse) {});
    }
}
