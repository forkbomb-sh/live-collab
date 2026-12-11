#include "Session.hpp"
#include "Net.hpp"
#include "Relay.hpp"

#include <Geode/binding/CCBlockLayer.hpp>
#include <Geode/binding/EditorUI.hpp>
#include <Geode/binding/FLAlertLayer.hpp>
#include <Geode/binding/GJAccountManager.hpp>
#include <Geode/binding/GameLevelManager.hpp>
#include <Geode/binding/GameManager.hpp>
#include <Geode/binding/GameObject.hpp>
#include <Geode/binding/GJGameLevel.hpp>
#include <Geode/binding/LevelEditorLayer.hpp>
#include <Geode/binding/LevelSettingsObject.hpp>

#include <Geode/cocos/support/zip_support/ZipUtils.h>

#include <chrono>
#include <algorithm>
#include <ctime>
#include <random>
#include <unordered_set>

using namespace geode::prelude;
using namespace collab;

// ---------------------------------------------------------------- helpers

static std::vector<std::string> splitLines(std::string const& s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t nl = s.find('\n', start);
        if (nl == std::string::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, nl - start));
        start = nl + 1;
    }
    return out;
}

static std::string clean(std::string s) {
    for (auto& c : s) {
        if (c == '\n' || c == '\r') c = ' ';
    }
    return s;
}

// object / header strings: strip trailing ';' so every copy compares equal
static std::string norm(std::string s) {
    while (!s.empty() && (s.back() == ';' || s.back() == '\n' || s.back() == '\r')) s.pop_back();
    return s;
}

static std::unordered_map<std::string, std::string> parseKV(std::string const& s) {
    std::unordered_map<std::string, std::string> out;
    size_t pos = 0;
    while (pos < s.size()) {
        size_t c1 = s.find(',', pos);
        if (c1 == std::string::npos) break;
        size_t c2 = s.find(',', c1 + 1);
        if (c2 == std::string::npos) c2 = s.size();
        out[s.substr(pos, c1 - pos)] = s.substr(c1 + 1, c2 - c1 - 1);
        pos = c2 + 1;
    }
    return out;
}

static int objIdOf(std::string const& str) {
    auto kv = parseKV(str);
    auto it = kv.find("1");
    if (it == kv.end()) return 0;
    return std::atoi(it->second.c_str());
}

static std::string timeNow() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &t);
    char buf[16];
    std::strftime(buf, sizeof(buf), "%H:%M:%S", &tm);
    return buf;
}

// The editor currently on screen, if any. Scans the running scene instead of
// trusting a global pointer, so it can never hand back a destroyed editor.
static LevelEditorLayer* findEditor() {
    auto scene = CCDirector::get()->getRunningScene();
    if (!scene || !scene->getChildren()) return nullptr;
    for (auto child : CCArrayExt<CCNode*>(scene->getChildren())) {
        if (auto ed = typeinfo_cast<LevelEditorLayer*>(child)) return ed;
    }
    return nullptr;
}

static std::string detectName() {
    if (auto am = GJAccountManager::get()) {
        if (!am->m_username.empty()) return clean(am->m_username);
    }
    if (auto gm = GameManager::get()) {
        if (!gm->m_playerName.empty()) return clean(gm->m_playerName);
    }
    return "Player";
}

static std::string randomPrefix() {
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<uint32_t> dist;
    return fmt::format("{:08x}", dist(gen));
}

// what kind of change happened between two versions of one object
static std::string describeEdit(std::string const& before, std::string const& after) {
    auto a = parseKV(before);
    auto b = parseKV(after);
    std::unordered_set<std::string> changed;
    for (auto& [k, v] : a) {
        auto it = b.find(k);
        if (it == b.end() || it->second != v) changed.insert(k);
    }
    for (auto& [k, v] : b) {
        if (!a.count(k)) changed.insert(k);
    }
    if (changed.empty()) return "edited";
    auto only = [&](std::initializer_list<const char*> keys) {
        for (auto& k : changed) {
            bool ok = false;
            for (auto key : keys) {
                if (k == key) ok = true;
            }
            if (!ok) return false;
        }
        return true;
    };
    if (only({ "2", "3" })) return "moved";
    if (only({ "6", "131", "132", "2", "3" })) return "rotated";
    if (only({ "32", "128", "129", "2", "3" })) return "scaled";
    if (only({ "4", "5" })) return "flipped";
    if (only({ "21", "22", "41", "42", "43", "44", "49", "50" })) return "recolored";
    if (only({ "57", "274" })) return "changed the groups of";
    if (only({ "20", "24", "25", "61" })) return "changed the layer of";
    return "edited";
}

// ---------------------------------------------------------------- SongInfo

std::string SongInfo::encode() const {
    return fmt::format("{}|{}|{}|{}", songID, audioTrack, clean(songIDs), clean(sfxIDs));
}

SongInfo SongInfo::decode(std::string const& s) {
    SongInfo out;
    std::vector<std::string> parts;
    size_t start = 0;
    while (true) {
        size_t bar = s.find('|', start);
        parts.push_back(s.substr(start, bar == std::string::npos ? std::string::npos : bar - start));
        if (bar == std::string::npos) break;
        start = bar + 1;
    }
    if (parts.size() > 0) out.songID = std::atoi(parts[0].c_str());
    if (parts.size() > 1) out.audioTrack = std::atoi(parts[1].c_str());
    if (parts.size() > 2) out.songIDs = parts[2];
    if (parts.size() > 3) out.sfxIDs = parts[3];
    return out;
}

SongInfo SongInfo::fromLevel(GJGameLevel* level) {
    SongInfo out;
    if (!level) return out;
    out.songID = level->m_songID;
    out.audioTrack = level->m_audioTrack;
    out.songIDs = level->m_songIDs;
    out.sfxIDs = level->m_sfxIDs;
    return out;
}

void SongInfo::applyTo(GJGameLevel* level) const {
    if (!level) return;
    level->m_songID = songID;
    level->m_audioTrack = audioTrack;
    level->m_songIDs = songIDs;
    level->m_sfxIDs = sfxIDs;
}

// ---------------------------------------------------------------- Session basics

Session& Session::get() {
    static Session inst;
    return inst;
}

void Session::addLog(std::string who, std::string text, LogKind kind) {
    LogEntry e{ timeNow(), std::move(who), std::move(text), kind };
    m_log.push_back(e);
    while (m_log.size() > 300) m_log.pop_front();
    if (onLog) onLog(e);
}

void Session::setStatus(Status s, std::string text) {
    m_status = s;
    m_statusText = std::move(text);
    if (onStateChanged) onStateChanged();
}

std::string Session::newId() {
    return m_idPrefix + "-" + std::to_string(++m_idCounter);
}

void Session::initHostState(LevelEditorLayer* ed) {
    m_role = Role::Host;
    m_myName = detectName();
    m_idPrefix = randomPrefix();
    m_idCounter = 0;
    m_editor = ed;
    m_wasInEditor = true;
    indexSilently();
    m_lastHeader = currentKey();
    m_pendingHeader.clear();
    m_syncTimer = 0;
    m_users = { m_myName };
}

static bool validRelayName(std::string const& n) {
    if (n.empty() || n.size() > 63) return false;
    for (char c : n) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
    }
    return true;
}

static std::string relayUrl(std::string const& name) {
    return "https://gd-collab-relay." + name + ".workers.dev";
}

bool Session::startHost(uint16_t port, std::string& err) {
    auto ed = findEditor();
    if (!ed) {
        err = "Open a level in the editor first.";
        return false;
    }
    stop();
    if (!Net::get().host(port, err)) return false;
    m_net = &Net::get();
    initHostState(ed);

    m_hostAddress.clear();
    auto ips = Net::localIPv4s();
    for (auto& ip : ips) {
        if (ip.starts_with("26.")) m_hostAddress = ip; // Radmin VPN
    }
    if (m_hostAddress.empty() && !ips.empty()) m_hostAddress = ips.front();
    if (m_hostAddress.empty()) m_hostAddress = "your Radmin IP";
    m_hostAddress += ":" + std::to_string(port);

    addLog("", "Started hosting on " + m_hostAddress, LogKind::Info);
    setStatus(Status::Live, "Hosting on " + m_hostAddress);
    return true;
}

bool Session::startHostOnline(std::string const& relayName, std::string& err) {
    auto ed = findEditor();
    if (!ed) {
        err = "Open a level in the editor first.";
        return false;
    }
    std::string name = relayName;
    for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (!validRelayName(name)) {
        err = "Type your Cloudflare name (letters, numbers and - only).";
        return false;
    }
    stop();
    m_net = &RelayTransport::get();
    m_relayName = name;
    initHostState(ed);
    m_hostAddress.clear();
    RelayTransport::get().startHost(relayUrl(name), m_myName);
    setStatus(Status::Connecting, "Creating room...");
    return true;
}

bool Session::startJoinOnline(std::string const& invite, std::string& err) {
    auto slash = invite.find('/');
    if (slash == std::string::npos || slash == 0 || slash + 1 >= invite.size()) {
        err = "Invites look like  name/ABC123  (or use your friend's Radmin IP).";
        return false;
    }
    std::string name = invite.substr(0, slash);
    std::string code = invite.substr(slash + 1);
    for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (!validRelayName(name) || code.size() < 4 || code.size() > 12) {
        err = "That invite doesn't look right. It should look like  name/ABC123";
        return false;
    }
    stop();
    m_net = &RelayTransport::get();
    m_role = Role::Client;
    m_myName = detectName();
    m_idPrefix = randomPrefix();
    m_idCounter = 0;
    m_hostAddress = invite;
    RelayTransport::get().startJoin(relayUrl(name), code, m_myName);
    setStatus(Status::Connecting, "Joining room...");
    return true;
}

bool Session::startJoin(std::string const& ip, uint16_t port, std::string& err) {
    stop();
    if (!Net::get().connect(ip, port, err)) return false;
    m_net = &Net::get();
    m_role = Role::Client;
    m_myName = detectName();
    m_idPrefix = randomPrefix();
    m_idCounter = 0;
    m_hostAddress = ip + ":" + std::to_string(port);
    setStatus(Status::Connecting, "Connecting to " + m_hostAddress + "...");
    return true;
}

void Session::stop(std::string const& reason) {
    bool wasActive = m_role != Role::None;
    Net::get().close();
    RelayTransport::get().close();
    m_net = nullptr;
    m_role = Role::None;
    m_users.clear();
    m_peerNames.clear();
    m_queued.clear();
    m_deferred.clear();
    m_byPtr.clear();
    m_byId.clear();
    if (!reason.empty()) addLog("", reason, LogKind::Error);
    else if (wasActive) addLog("", "Collab session ended.", LogKind::Info);
    setStatus(Status::Idle, reason);
}

void Session::requestResync() {
    if (m_role != Role::Client || m_status != Status::Live) return;
    if (m_net) m_net->broadcast("resync");
    addLog("", "Asked the host for a fresh copy of the level...", LogKind::Info);
}

// ---------------------------------------------------------------- editor tracking

std::string Session::currentKey() const {
    if (!m_editor || !m_editor->m_levelSettings) return "";
    // drop kS39 (which colour page you're looking at): it isn't a real level change
    auto header = norm(m_editor->m_levelSettings->getSaveString());
    std::string filtered;
    size_t pos = 0;
    while (pos < header.size()) {
        size_t c1 = header.find(',', pos);
        if (c1 == std::string::npos) break;
        size_t c2 = header.find(',', c1 + 1);
        if (c2 == std::string::npos) c2 = header.size();
        if (header.compare(pos, c1 - pos, "kS39") != 0) {
            filtered.append(header, pos, c2 - pos);
            filtered.push_back(',');
        }
        pos = c2 + 1;
    }
    return filtered + "\x1E" + SongInfo::fromLevel(m_editor->m_level).encode();
}

std::string Session::currentHeader() const {
    if (!m_editor || !m_editor->m_levelSettings) return "";
    return clean(norm(m_editor->m_levelSettings->getSaveString()));
}

void Session::onEditorChanged(LevelEditorLayer* ed) {
    m_byPtr.clear();
    m_byId.clear();
    m_deferred.clear();

    if (!ed) {
        m_editor = nullptr;
        if (!m_reloading && m_wasInEditor && m_role != Role::None) {
            stop("You left the editor, so the collab session ended.");
        }
        m_wasInEditor = false;
        return;
    }

    m_editor = ed;
    m_wasInEditor = true;

    bool hadPending = m_pending.has_value();
    if (hadPending && m_role != Role::None) {
        mapPending(*m_pending);
        if (m_pending->camera && ed->m_objectLayer) {
            ed->m_objectLayer->setPosition(m_pending->camera->first);
            ed->m_objectLayer->setScale(m_pending->camera->second);
        }
    }
    m_pending.reset();
    m_reloading = false;
    m_reloadLevel = nullptr;

    if (m_role == Role::None) return;
    if (!hadPending) indexSilently();
    m_lastHeader = currentKey();
    m_pendingHeader.clear();
    m_syncTimer = 0;
}

void Session::indexSilently() {
    m_byPtr.clear();
    m_byId.clear();
    if (!m_editor || !m_editor->m_objects) return;
    for (auto obj : CCArrayExt<GameObject*>(m_editor->m_objects)) {
        auto id = newId();
        m_byPtr[obj] = { id, norm(obj->getSaveString(m_editor)) };
        m_byId[id] = obj;
    }
}

// After a (re)load, match the objects the editor created to the network ids we were sent.
void Session::mapPending(Pending const& p) {
    m_byPtr.clear();
    m_byId.clear();
    if (!m_editor || !m_editor->m_objects) return;

    std::unordered_map<std::string, std::vector<std::string>> byStr;
    for (auto it = p.objs.rbegin(); it != p.objs.rend(); ++it) {
        byStr[norm(it->second)].push_back(it->first);
    }

    std::unordered_set<std::string> used;
    std::vector<std::pair<GameObject*, std::string>> unmatched;
    for (auto obj : CCArrayExt<GameObject*>(m_editor->m_objects)) {
        auto s = norm(obj->getSaveString(m_editor));
        auto it = byStr.find(s);
        if (it != byStr.end() && !it->second.empty()) {
            auto id = it->second.back();
            it->second.pop_back();
            used.insert(id);
            m_byPtr[obj] = { id, s };
            m_byId[id] = obj;
        }
        else {
            unmatched.push_back({ obj, s });
        }
    }

    // anything that didn't match exactly (number formatting etc.) is paired up in order
    size_t next = 0;
    for (auto& [obj, s] : unmatched) {
        std::string id;
        while (next < p.objs.size() && used.count(p.objs[next].first)) next++;
        if (next < p.objs.size()) {
            id = p.objs[next].first;
            used.insert(id);
        }
        else {
            id = newId();
        }
        m_byPtr[obj] = { id, s };
        m_byId[id] = obj;
    }
}

Session::Ops Session::diff() {
    Ops ops;
    if (!m_editor || !m_editor->m_objects) return ops;

    std::unordered_set<GameObject*> seen;
    seen.reserve(m_byPtr.size() + 64);

    for (auto obj : CCArrayExt<GameObject*>(m_editor->m_objects)) {
        seen.insert(obj);
        auto s = norm(obj->getSaveString(m_editor));
        auto it = m_byPtr.find(obj);
        if (it == m_byPtr.end()) {
            auto id = newId();
            m_byPtr[obj] = { id, s };
            m_byId[id] = obj;
            ops.add.push_back({ id, s });
        }
        else if (it->second.str != s) {
            ops.old[it->second.id] = it->second.str;
            it->second.str = s;
            m_deferred.erase(it->second.id); // your newer change wins over a waiting remote one
            ops.edit.push_back({ it->second.id, s });
        }
    }

    for (auto it = m_byPtr.begin(); it != m_byPtr.end();) {
        if (!seen.count(it->first)) {
            ops.rem.push_back(it->second.id);
            ops.old[it->second.id] = it->second.str;
            m_byId.erase(it->second.id);
            m_deferred.erase(it->second.id);
            it = m_byPtr.erase(it);
        }
        else {
            ++it;
        }
    }
    return ops;
}

ObjList Session::snapshotList() const {
    ObjList out;
    if (!m_editor || !m_editor->m_objects) return out;
    out.reserve(m_byPtr.size());
    for (auto obj : CCArrayExt<GameObject*>(m_editor->m_objects)) {
        auto it = m_byPtr.find(obj);
        if (it != m_byPtr.end()) out.push_back({ it->second.id, it->second.str });
    }
    return out;
}

bool Session::blockingLayerOpen() const {
    auto scene = CCDirector::get()->getRunningScene();
    if (!scene) return true;
    if (!scene->getChildren()) return false;
    for (auto child : CCArrayExt<CCNode*>(scene->getChildren())) {
        if (!typeinfo_cast<FLAlertLayer*>(child) && !typeinfo_cast<CCBlockLayer*>(child)) continue;
        if (child->getID().starts_with(GEODE_MOD_ID)) continue; // our own popups are fine
        return true;
    }
    return false;
}

bool Session::canApplyRemote() const {
    return m_editor && !m_reloading && m_editor->m_playbackMode == PlaybackMode::Not && !blockingLayerOpen();
}

// ---------------------------------------------------------------- applying friends' changes

void Session::applyAdd(std::string const& id, std::string const& str) {
    auto it = m_byId.find(id);
    if (it != m_byId.end()) {
        GameObject* obj = it->second;
        auto tr = m_byPtr.find(obj);
        if (tr != m_byPtr.end() && tr->second.str == str) return;
        if (obj->m_isSelected) {
            // you're holding this object right now: apply once you let go
            m_deferred[id] = { false, str };
            return;
        }
        m_editor->removeObject(obj, true);
        m_byPtr.erase(obj);
        m_byId.erase(it);
    }
    auto arr = m_editor->createObjectsFromString(str, true, true);
    if (!arr || arr->count() == 0) return;
    auto obj = static_cast<GameObject*>(arr->objectAtIndex(0));
    m_byPtr[obj] = { id, norm(obj->getSaveString(m_editor)) };
    m_byId[id] = obj;
}

void Session::applyRemove(std::string const& id) {
    auto it = m_byId.find(id);
    if (it == m_byId.end()) return;
    GameObject* obj = it->second;
    if (obj->m_isSelected) {
        m_deferred[id] = { true, "" };
        return;
    }
    m_editor->removeObject(obj, true);
    m_byPtr.erase(obj);
    m_byId.erase(it);
}

void Session::processDeferred() {
    if (m_deferred.empty() || !canApplyRemote()) return;
    std::vector<std::pair<std::string, Deferred>> ready;
    std::vector<std::string> drop;
    for (auto& [id, d] : m_deferred) {
        auto it = m_byId.find(id);
        if (it == m_byId.end()) {
            drop.push_back(id);
            continue;
        }
        GameObject* obj = it->second;
        if (obj->m_isSelected) continue; // still holding it
        // if you changed it meanwhile, your version already went out, so skip theirs
        auto tr = m_byPtr.find(obj);
        if (tr == m_byPtr.end() || tr->second.str != norm(obj->getSaveString(m_editor))) {
            drop.push_back(id);
            continue;
        }
        ready.push_back({ id, d });
    }
    for (auto& id : drop) m_deferred.erase(id);
    for (auto& [id, d] : ready) {
        m_deferred.erase(id);
        if (d.remove) applyRemove(id);
        else applyAdd(id, d.str);
    }
}

// Forget objects you deleted since the last check (so we never touch freed memory)
// and tell everyone about those deletions.
void Session::purgeDeleted() {
    if (!m_editor || !m_editor->m_objects) return;
    std::unordered_set<GameObject*> alive;
    alive.reserve(m_byPtr.size() + 64);
    for (auto obj : CCArrayExt<GameObject*>(m_editor->m_objects)) alive.insert(obj);
    Ops ops;
    for (auto it = m_byPtr.begin(); it != m_byPtr.end();) {
        if (!alive.count(it->first)) {
            ops.rem.push_back(it->second.id);
            ops.old[it->second.id] = it->second.str;
            m_byId.erase(it->second.id);
            m_deferred.erase(it->second.id);
            it = m_byPtr.erase(it);
        }
        else {
            ++it;
        }
    }
    if (!ops.empty()) {
        sendOps(ops);
        logOps("You", ops);
    }
}

void Session::applyRemoteOps(std::string const& from, std::string const& payload) {
    auto lines = splitLines(payload);
    Ops applied;
    for (size_t i = 2; i < lines.size(); i++) {
        auto const& line = lines[i];
        if (line.size() < 3) continue;
        char type = line[0];
        size_t sp = line.find(' ', 2);
        std::string id = line.substr(2, sp == std::string::npos ? std::string::npos : sp - 2);

        auto existing = m_byId.find(id);
        std::string oldStr;
        if (existing != m_byId.end()) {
            auto tr = m_byPtr.find(existing->second);
            if (tr != m_byPtr.end()) oldStr = tr->second.str;
        }

        if (type == 'R') {
            if (existing == m_byId.end()) continue;
            applied.old[id] = oldStr;
            applied.rem.push_back(id);
            applyRemove(id);
        }
        else if ((type == 'A' || type == 'E') && sp != std::string::npos) {
            auto str = norm(line.substr(sp + 1));
            if (existing == m_byId.end()) {
                applied.add.push_back({ id, str });
            }
            else if (oldStr != str) {
                applied.old[id] = oldStr;
                applied.edit.push_back({ id, str });
            }
            applyAdd(id, str);
        }
    }
    logOps(from, applied);
    if (m_editor && m_editor->m_editorUI) m_editor->m_editorUI->updateButtons();
}

// ---------------------------------------------------------------- reload (join / settings change / resync)

void Session::reloadWith(GJGameLevel* level, std::string const& header, SongInfo const& song, ObjList objs, bool keepCamera) {
    if (!level) return;
    std::string full = norm(header) + ";";
    for (auto& [id, s] : objs) {
        full += s;
        full += ';';
    }
    level->m_levelString = ZipUtils::compressString(full, false, 6, 0);
    song.applyTo(level);

    Pending p;
    p.objs = std::move(objs);
    if (keepCamera && m_editor && m_editor->m_objectLayer) {
        p.camera = std::make_pair(m_editor->m_objectLayer->getPosition(), m_editor->m_objectLayer->getScale());
    }
    m_pending = std::move(p);
    m_reloading = true;
    m_reloadLevel = level;
    m_byPtr.clear();
    m_byId.clear();
    m_deferred.clear();

    if (findEditor()) {
        // leave the editor first (to an empty scene), then open the fresh copy a moment later
        CCDirector::get()->replaceScene(CCScene::create());
        m_reloadDelay = 0.15f;
    }
    else {
        m_reloadDelay = 0.01f;
    }
}

std::string Session::buildState(std::string const& kind) const {
    std::string msg = kind + "\n";
    if (kind == "welcome") {
        msg += m_myName + "\n";
        msg += clean(m_editor && m_editor->m_level ? std::string(m_editor->m_level->m_levelName) : std::string("Collab level")) + "\n";
    }
    msg += SongInfo::fromLevel(m_editor ? m_editor->m_level : nullptr).encode() + "\n";
    msg += currentHeader();
    for (auto& [id, s] : snapshotList()) {
        msg += "\nO " + id + " " + s;
    }
    return msg;
}

void Session::receiveState(std::vector<std::string> const& lines, size_t first, std::string const& levelName) {
    // lines[first] = song, lines[first+1] = header, rest = "O id str"
    if (lines.size() < first + 2) return;
    auto song = SongInfo::decode(lines[first]);
    auto header = lines[first + 1];
    ObjList objs;
    for (size_t i = first + 2; i < lines.size(); i++) {
        auto const& line = lines[i];
        if (line.size() < 3 || line[0] != 'O') continue;
        size_t sp = line.find(' ', 2);
        if (sp == std::string::npos) continue;
        objs.push_back({ line.substr(2, sp - 2), norm(line.substr(sp + 1)) });
    }
    size_t count = objs.size();

    GJGameLevel* level = nullptr;
    if (!levelName.empty()) {
        // first join: make a brand new local level for the collab
        level = GameLevelManager::get()->createNewLevel();
        if (level) level->m_levelName = levelName;
    }
    else if (m_editor) {
        level = m_editor->m_level;
    }
    if (!level) {
        stop("Couldn't create a level to load your friend's build into.");
        return;
    }
    reloadWith(level, header, song, std::move(objs), levelName.empty());
    addLog("", fmt::format("Loaded the level from the host ({} objects).", count), LogKind::Info);
}

// ---------------------------------------------------------------- networking

void Session::broadcastUsers() {
    m_users = { m_myName };
    for (auto& [peer, name] : m_peerNames) m_users.push_back(name);
    std::string msg = "users";
    for (auto& u : m_users) msg += "\n" + u;
    if (m_net) m_net->broadcast(msg);
    if (onStateChanged) onStateChanged();
}

void Session::sendOps(Ops const& ops) {
    std::string msg = "ops\n" + m_myName;
    for (auto& [id, s] : ops.add) msg += "\nA " + id + " " + s;
    for (auto& [id, s] : ops.edit) msg += "\nE " + id + " " + s;
    for (auto& id : ops.rem) msg += "\nR " + id;
    if (m_net) m_net->broadcast(msg);
}

void Session::handleHello(int peer, std::vector<std::string> const& lines) {
    auto& net = *m_net;
    std::string ver = lines.size() > 1 ? lines[1] : "";
    std::string name = lines.size() > 2 ? clean(lines[2]) : "Player";
    if (ver != PROTOCOL_VERSION) {
        net.send(peer, "reject\nYou and the host have different versions of the collab mod. Use the same .geode file.");
        net.kick(peer);
        return;
    }
    // make sure everyone is up to date, then hand the newcomer the whole level
    if (m_editor->m_playbackMode == PlaybackMode::Not) {
        auto ops = diff();
        if (!ops.empty()) {
            sendOps(ops);
            logOps("You", ops);
        }
    }
    m_peerNames[peer] = name;
    net.send(peer, buildState("welcome"));
    net.broadcast("info\n" + name + " joined", peer);
    addLog(name, "joined the level", LogKind::Info);
    broadcastUsers();
}

// messages that only touch session state (handled right away)
void Session::handleEvent(int peer, std::string const& msg) {
    auto lines = splitLines(msg);
    auto const& type = lines[0];

    if (m_role == Role::Host) {
        return; // hello / resync / ops / header go through the queue
    }

    // client
    if (type == "welcome") {
        if (lines.size() < 5) return;
        std::string hostName = lines[1];
        std::string levelName = lines[2] + " (collab)";
        m_queued.clear(); // older than the level we just got
        setStatus(Status::Live, "Connected to " + hostName);
        receiveState(lines, 3, levelName);
    }
    else if (type == "users") {
        m_users.assign(lines.begin() + 1, lines.end());
        if (onStateChanged) onStateChanged();
    }
    else if (type == "info") {
        if (lines.size() > 1) addLog("", lines[1], LogKind::Info);
    }
    else if (type == "reject") {
        stop("Couldn't join: " + (lines.size() > 1 ? lines[1] : std::string("rejected")));
    }
}

void Session::update(float dt) {
    // 1. network
    if (m_net) { // keep polling even after a close, so the "why" reaches the screen
        auto& net = *m_net;
        for (auto& ev : net.poll()) {
            if (!m_net) break; // session ended while handling an earlier event
            if (ev.kind == NetEvent::Kind::Connected) {
                if (m_role == Role::Client) {
                    net.broadcast(std::string("hello\n") + PROTOCOL_VERSION + "\n" + m_myName);
                    setStatus(Status::WaitingForLevel, "Downloading the level...");
                }
                else if (m_role == Role::Host && ev.peer == 0 && m_status == Status::Connecting) {
                    // online room is ready
                    m_hostAddress = m_relayName + "/" + RelayTransport::get().code();
                    addLog("", "Room ready. Invite: " + m_hostAddress, LogKind::Info);
                    setStatus(Status::Live, "Room code: " + RelayTransport::get().code());
                }
            }
            else if (ev.kind == NetEvent::Kind::Disconnected) {
                if (m_role == Role::Host && ev.peer == 0) {
                    stop("Online room closed: " + ev.data);
                    return;
                }
                if (m_role == Role::Host) {
                    auto it = m_peerNames.find(ev.peer);
                    if (it != m_peerNames.end()) {
                        auto name = it->second;
                        m_peerNames.erase(it);
                        addLog(name, "left", LogKind::Info);
                        net.broadcast("info\n" + name + " left");
                        broadcastUsers();
                    }
                }
                else if (m_role == Role::Client) {
                    if (m_status == Status::Connecting) stop("Couldn't connect: " + ev.data);
                    else stop("Lost connection to the host: " + ev.data);
                    return;
                }
            }
            else {
                auto nl = ev.data.find('\n');
                auto type = ev.data.substr(0, nl);
                if (type == "ops" || type == "header" || type == "state" || ((type == "hello" || type == "resync") && m_role == Role::Host)) {
                    if (m_role == Role::Host && type != "hello" && !m_peerNames.count(ev.peer)) continue; // said no hello
                    m_queued.push_back({ ev.peer, std::move(ev.data) });
                }
                else {
                    handleEvent(ev.peer, ev.data);
                }
                if (m_role == Role::None) return; // got rejected
            }
        }
    }

    // 2. editor appeared / disappeared
    auto ed = findEditor();
    if (ed != m_editor) onEditorChanged(ed);

    // 3. finish a pending editor reload
    if (m_reloading && m_reloadLevel) {
        m_reloadDelay -= dt;
        if (m_reloadDelay <= 0) {
            if (findEditor()) {
                m_reloadDelay = 0.05f; // old editor still shutting down
            }
            else {
                CCDirector::get()->replaceScene(LevelEditorLayer::scene(m_reloadLevel, false));
                m_reloadLevel = nullptr; // onEditorChanged finishes the job
            }
        }
    }

    if (m_role == Role::None || m_status != Status::Live || !m_net) return;
    auto& net = *m_net;

    // 4. apply friends' changes when it's safe (not playtesting, no popup open)
    bool purged = false;
    while (!m_queued.empty()) {
        auto const& front = m_queued.front();
        bool isHello = front.second.starts_with("hello") || front.second.starts_with("resync");
        if (isHello ? (!m_editor || m_reloading) : !canApplyRemote()) break;
        if (!isHello && !purged) {
            purgeDeleted();
            purged = true;
        }

        auto [peer, msg] = std::move(m_queued.front());
        m_queued.pop_front();
        auto lines = splitLines(msg);
        auto const& type = lines[0];
        if (type == "hello") {
            if (net.hasPeer(peer)) handleHello(peer, lines);
        }
        else if (type == "resync") {
            if (net.hasPeer(peer)) net.send(peer, buildState("state"));
        }
        else if (type == "ops" && lines.size() >= 2) {
            applyRemoteOps(lines[1], msg);
            if (m_role == Role::Host) net.broadcast(msg, peer); // pass it on to everyone else
        }
        else if (type == "header" && lines.size() >= 4) {
            if (m_role == Role::Host) net.broadcast(msg, peer);
            // send anything you changed first, then reload with the new settings
            auto ops = diff();
            if (!ops.empty()) {
                sendOps(ops);
                logOps("You", ops);
            }
            addLog(lines[1], "changed the level settings / song", LogKind::Edit);
            reloadWith(m_editor->m_level, lines[3], SongInfo::decode(lines[2]), snapshotList(), true);
            break; // the editor is about to be replaced
        }
        else if (type == "state" && m_role == Role::Client) {
            receiveState(lines, 1, "");
            break;
        }
    }

    if (!m_deferred.empty() && canApplyRemote()) {
        if (!purged) purgeDeleted();
        processDeferred();
    }

    // 5. look for your own changes and send them.
    // The check costs time on big levels, so it measures itself and slows down
    // if needed (small levels: every few frames; big ones: up to twice a second).
    m_syncTimer += dt;
    m_headerTimer += dt;
    if (!m_editor || m_reloading || m_editor->m_playbackMode != PlaybackMode::Not) {
        m_syncTimer = 0;
        return;
    }

    if (m_syncTimer >= m_syncInterval) {
        m_syncTimer = 0;
        auto t0 = std::chrono::steady_clock::now();
        auto ops = diff();
        float cost = std::chrono::duration<float>(std::chrono::steady_clock::now() - t0).count();
        m_syncInterval = std::clamp(cost * 8.f, 0.03f, 0.5f);
        if (!ops.empty()) {
            sendOps(ops);
            logOps("You", ops);
        }
    }

    // level settings / colours / song: wait until they stop changing for a second
    if (m_headerTimer >= 0.25f) {
        m_headerTimer = 0;
        auto key = currentKey();
        if (key != m_lastHeader) {
            if (key != m_pendingHeader) {
                m_pendingHeader = key;
                m_headerStableTime = 0;
            }
            else {
                m_headerStableTime += 0.25f;
                if (m_headerStableTime >= 1.0f) {
                    m_lastHeader = key;
                    m_pendingHeader.clear();
                    net.broadcast("header\n" + m_myName + "\n" + SongInfo::fromLevel(m_editor->m_level).encode() + "\n" + currentHeader());
                    addLog("You", "changed the level settings / song", LogKind::Edit);
                }
            }
        }
    }
}

// ---------------------------------------------------------------- activity log text

void Session::logOps(std::string const& who, Ops const& ops) {
    auto nameOf = [](std::string const& str) { return objectName(objIdOf(str)); };

    if (ops.add.size() == 1) {
        auto kv = parseKV(ops.add[0].second);
        auto x = std::atoi(kv["2"].c_str());
        auto y = std::atoi(kv["3"].c_str());
        addLog(who, fmt::format("placed {} at ({}, {})", nameOf(ops.add[0].second), x, y), LogKind::Place);
    }
    else if (ops.add.size() > 1) {
        addLog(who, fmt::format("placed {} objects", ops.add.size()), LogKind::Place);
    }

    if (ops.rem.size() == 1) {
        auto it = ops.old.find(ops.rem[0]);
        addLog(who, "deleted " + (it != ops.old.end() ? nameOf(it->second) : std::string("an object")), LogKind::Remove);
    }
    else if (ops.rem.size() > 1) {
        addLog(who, fmt::format("deleted {} objects", ops.rem.size()), LogKind::Remove);
    }

    if (!ops.edit.empty()) {
        std::string verb;
        bool same = true;
        for (auto& [id, s] : ops.edit) {
            auto it = ops.old.find(id);
            auto v = it != ops.old.end() ? describeEdit(it->second, s) : std::string("edited");
            if (verb.empty()) verb = v;
            else if (verb != v) same = false;
        }
        if (!same) verb = "edited";
        if (ops.edit.size() == 1) addLog(who, verb + " " + nameOf(ops.edit[0].second), LogKind::Edit);
        else addLog(who, fmt::format("{} {} objects", verb, ops.edit.size()), LogKind::Edit);
    }
}

std::string collab::objectName(int id) {
    static const std::unordered_map<int, const char*> names = {
        { 1, "a Block" }, { 8, "a Spike" }, { 39, "a Half Spike" }, { 103, "a Small Spike" },
        { 35, "a Yellow Pad" }, { 67, "a Blue Pad" }, { 140, "a Pink Pad" }, { 1332, "a Red Pad" },
        { 36, "a Yellow Orb" }, { 84, "a Blue Orb" }, { 141, "a Pink Orb" }, { 1022, "a Green Orb" },
        { 1330, "a Black Orb" }, { 1333, "a Red Orb" }, { 1704, "a Green Dash Orb" }, { 1751, "a Pink Dash Orb" },
        { 12, "a Cube Portal" }, { 13, "a Ship Portal" }, { 47, "a Ball Portal" }, { 111, "a UFO Portal" },
        { 660, "a Wave Portal" }, { 745, "a Robot Portal" }, { 1331, "a Spider Portal" }, { 1933, "a Swing Portal" },
        { 10, "a Blue Gravity Portal" }, { 11, "a Yellow Gravity Portal" }, { 2926, "a Green Gravity Portal" },
        { 45, "a Mirror Portal" }, { 46, "an Unmirror Portal" }, { 99, "a Normal Size Portal" }, { 101, "a Mini Portal" },
        { 286, "a Dual Portal" }, { 287, "an Undual Portal" }, { 747, "a Teleport Portal" },
        { 200, "a Slow Speed Portal" }, { 201, "a Normal Speed Portal" }, { 202, "a Fast Speed Portal" },
        { 203, "a Faster Speed Portal" }, { 1334, "a Fastest Speed Portal" },
        { 31, "a Start Pos" }, { 914, "a Text object" }, { 1329, "a User Coin" }, { 142, "a Secret Coin" },
        { 899, "a Color trigger" }, { 901, "a Move trigger" }, { 1006, "a Pulse trigger" }, { 1007, "an Alpha trigger" },
        { 1049, "a Toggle trigger" }, { 1268, "a Spawn trigger" }, { 1346, "a Rotate trigger" }, { 1347, "a Follow trigger" },
        { 1520, "a Shake trigger" }, { 1585, "an Animate trigger" }, { 1595, "a Touch trigger" }, { 1611, "a Count trigger" },
        { 1616, "a Stop trigger" }, { 1811, "an Instant Count trigger" }, { 1812, "an On Death trigger" },
        { 1814, "a Follow Player Y trigger" }, { 1815, "a Collision trigger" }, { 1816, "a Collision Block" },
        { 1817, "a Pickup trigger" }, { 1912, "a Random trigger" }, { 1913, "a Zoom trigger" }, { 1914, "a Static Camera trigger" },
        { 1916, "a Camera Offset trigger" }, { 1917, "a Reverse trigger" }, { 1932, "a Player Control trigger" },
        { 1934, "a Song trigger" }, { 1935, "a Time Warp trigger" }, { 2067, "a Scale trigger" }, { 2899, "an Options trigger" },
        { 3600, "an End trigger" }, { 3602, "an SFX trigger" }, { 3604, "an Event trigger" }, { 3609, "a UI trigger" },
        { 3613, "a Gradient trigger" }, { 2903, "a Gradient trigger" }, { 1615, "a Counter label" }, { 2016, "a Camera Guide" },
    };
    auto it = names.find(id);
    if (it != names.end()) return it->second;
    return id > 0 ? fmt::format("object #{}", id) : std::string("an object");
}
