#pragma once
#include <Geode/Geode.hpp>
#include "Transport.hpp"
#include <deque>
#include <functional>
#include <optional>
#include <unordered_map>

namespace collab {

constexpr const char* PROTOCOL_VERSION = "1";
constexpr uint16_t DEFAULT_PORT = 7777;

enum class LogKind { Place, Remove, Edit, Info, Error };

struct LogEntry {
    std::string time; // "18:04:12"
    std::string who;
    std::string text;
    LogKind kind;
};

struct SongInfo {
    int songID = 0;
    int audioTrack = 0;
    std::string songIDs;
    std::string sfxIDs;
    std::string encode() const;
    static SongInfo decode(std::string const& s);
    static SongInfo fromLevel(GJGameLevel* level);
    void applyTo(GJGameLevel* level) const;
    bool operator==(SongInfo const&) const = default;
};

using ObjList = std::vector<std::pair<std::string, std::string>>; // (network id, object string)

class Session {
public:
    enum class Role { None, Host, Client };
    enum class Status { Idle, Connecting, WaitingForLevel, Live };

    static Session& get();

    // --- actions from the UI ---
    bool startHost(uint16_t port, std::string& err); // must be called from inside the editor
    bool startJoin(std::string const& ip, uint16_t port, std::string& err);
    // Online (Cloudflare relay). Needs the Cloudflare name you deployed the relay under.
    bool startHostOnline(std::string const& relayName, std::string& err);
    // invite looks like  yourfriendsname/KQ7M2X
    bool startJoinOnline(std::string const& invite, std::string& err);
    void stop(std::string const& reason = "");
    void requestResync(); // client: re-download the level from the host

    // --- state for the UI ---
    Role role() const { return m_role; }
    Status status() const { return m_status; }
    std::string const& statusText() const { return m_statusText; }
    std::vector<std::string> const& users() const { return m_users; }
    std::deque<LogEntry> const& log() const { return m_log; }
    std::string const& myName() const { return m_myName; }
    std::string const& hostAddress() const { return m_hostAddress; }

    // UI listens to this to show the on-screen feed
    std::function<void(LogEntry const&)> onLog;
    // UI listens to this to refresh popups when state changes
    std::function<void()> onStateChanged;

    void update(float dt); // called every frame by a global ticker
    void addLog(std::string who, std::string text, LogKind kind);

private:
    struct Tracked {
        std::string id;
        std::string str;
    };
    struct Ops {
        ObjList add, edit;
        std::vector<std::string> rem;
        std::unordered_map<std::string, std::string> old; // previous strings (for the log)
        bool empty() const { return add.empty() && edit.empty() && rem.empty(); }
    };
    struct Deferred {
        bool remove;
        std::string str;
    };
    struct Pending {
        ObjList objs;
        std::optional<std::pair<cocos2d::CCPoint, float>> camera;
    };

    // editor tracking
    void onEditorChanged(LevelEditorLayer* ed);
    void indexSilently();
    void mapPending(Pending const& p);
    Ops diff();
    bool canApplyRemote() const;
    void applyRemoteOps(std::string const& from, std::string const& payload);
    void applyAdd(std::string const& id, std::string const& str);
    void applyRemove(std::string const& id);
    void processDeferred();
    void purgeDeleted();
    void handleHello(int peer, std::vector<std::string> const& lines);
    std::string currentHeader() const;
    ObjList snapshotList() const;
    std::string newId();

    // networking
    void handleEvent(int peer, std::string const& msg);
    void sendOps(Ops const& ops);
    std::string buildState(std::string const& kind) const; // "welcome"/"state" message
    void receiveState(std::vector<std::string> const& lines, size_t first, std::string const& levelName);
    void broadcastUsers();
    void reloadWith(GJGameLevel* level, std::string const& header, SongInfo const& song, ObjList objs, bool keepCamera);
    void setStatus(Status s, std::string text);

    // logging helpers
    void logOps(std::string const& who, Ops const& ops);
    std::string currentKey() const;
    bool blockingLayerOpen() const;

    Role m_role = Role::None;
    Status m_status = Status::Idle;
    std::string m_statusText;
    std::string m_myName;
    std::string m_hostAddress;
    std::string m_relayName;
    std::vector<std::string> m_users;
    std::unordered_map<int, std::string> m_peerNames; // host only
    std::deque<LogEntry> m_log;

    LevelEditorLayer* m_editor = nullptr;
    bool m_wasInEditor = false;
    std::unordered_map<GameObject*, Tracked> m_byPtr;
    std::unordered_map<std::string, GameObject*> m_byId;
    std::unordered_map<std::string, Deferred> m_deferred;
    std::deque<std::pair<int, std::string>> m_queued; // remote messages waiting for a safe moment
    std::string m_idPrefix;
    uint64_t m_idCounter = 0;
    float m_syncTimer = 0;
    float m_syncInterval = 0.05f; // adapts: bigger levels get checked a little less often
    float m_headerTimer = 0;
    Transport* m_net = nullptr;
    void initHostState(LevelEditorLayer* ed);

    std::string m_lastHeader;
    std::string m_pendingHeader;
    float m_headerStableTime = 0;

    // editor reload
    bool m_reloading = false;
    float m_reloadDelay = 0;
    geode::Ref<GJGameLevel> m_reloadLevel = nullptr;
    std::optional<Pending> m_pending;
};

// GD-flavoured names for the log ("Spike", "Move trigger", ...)
std::string objectName(int id);

} // namespace collab
