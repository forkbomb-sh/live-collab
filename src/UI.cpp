// All the GD-style menus: the collab button in the editor, the Join Friend
// button in the Create menu, the popups, and the on-screen activity feed.

#include "Session.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/CreatorLayer.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/ui/BasedButtonSprite.hpp>
#include <Geode/ui/NineSlice.hpp>
#include <Geode/ui/Notification.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/ScrollLayer.hpp>
#include <Geode/ui/TextInput.hpp>

using namespace geode::prelude;
using namespace collab;

static ccColor3B colorFor(LogKind kind) {
    switch (kind) {
        case LogKind::Place: return { 120, 255, 120 };
        case LogKind::Remove: return { 255, 120, 120 };
        case LogKind::Edit: return { 255, 220, 100 };
        case LogKind::Error: return { 255, 150, 80 };
        default: return { 150, 210, 255 };
    }
}

static std::string lineFor(LogEntry const& e, bool withSeconds) {
    std::string time = withSeconds ? e.time : e.time.substr(0, 5);
    if (e.who.empty()) return "[" + time + "] " + e.text;
    return "[" + time + "] " + e.who + " " + e.text;
}

static CCMenuItemSpriteExtra* makeButton(const char* text, const char* bg, CCObject* target, SEL_MenuHandler cb, float scale = .8f) {
    auto spr = ButtonSprite::create(text, "goldFont.fnt", bg, scale);
    return CCMenuItemSpriteExtra::create(spr, target, cb);
}

static CCLabelBMFont* makeText(std::string const& text, const char* font, float scale, float maxWidth) {
    auto label = CCLabelBMFont::create(text.c_str(), font);
    label->setAlignment(kCCTextAlignmentCenter);
    label->setScale(scale);
    if (label->getScaledContentSize().width > maxWidth) {
        label->setScale(scale * maxWidth / label->getScaledContentSize().width);
    }
    return label;
}

// ================================================================== activity log popup

class LogPopup : public geode::Popup {
protected:
    bool init() {
        if (!Popup::init(420.f, 270.f)) return false;
        this->setID("log-popup"_spr);
        this->setTitle("Activity Log");

        CCSize listSize = { 380.f, 200.f };
        auto bg = NineSlice::create("square02b_001.png");
        bg->setColor({ 0, 0, 0 });
        bg->setOpacity(90);
        bg->setContentSize(listSize + CCSize(6.f, 6.f));
        m_mainLayer->addChildAtPosition(bg, Anchor::Center, { 0.f, -12.f });

        auto scroll = ScrollLayer::create(listSize);
        scroll->ignoreAnchorPointForPosition(false);
        m_mainLayer->addChildAtPosition(scroll, Anchor::Center, { 0.f, -12.f });

        auto const& log = Session::get().log();
        const float lineH = 14.f;
        float totalH = std::max(listSize.height, lineH * static_cast<float>(log.size()) + 6.f);
        scroll->m_contentLayer->setContentSize({ listSize.width, totalH });

        if (log.empty()) {
            auto empty = makeText("Nothing yet. Place a block!", "bigFont.fnt", .4f, 340.f);
            empty->setOpacity(150);
            empty->setPosition({ listSize.width / 2, totalH - 30.f });
            scroll->m_contentLayer->addChild(empty);
        }

        // newest at the top
        int i = 0;
        for (auto it = log.rbegin(); it != log.rend(); ++it, ++i) {
            auto label = CCLabelBMFont::create(lineFor(*it, true).c_str(), "chatFont.fnt");
            label->setAnchorPoint({ 0.f, .5f });
            label->setScale(.6f);
            if (label->getScaledContentSize().width > listSize.width - 12.f) {
                label->setScale(.6f * (listSize.width - 12.f) / label->getScaledContentSize().width);
            }
            label->setColor(colorFor(it->kind));
            label->setPosition({ 6.f, totalH - 10.f - lineH * static_cast<float>(i) });
            scroll->m_contentLayer->addChild(label);
        }
        scroll->scrollToTop();
        return true;
    }

public:
    static LogPopup* create() {
        auto ret = new LogPopup();
        if (ret->init()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

// ================================================================== editor popup (host / session info)

class CollabPopup : public geode::Popup {
protected:
    TextInput* m_portInput = nullptr;
    TextInput* m_nameInput = nullptr;
    CCLabelBMFont* m_statusLabel = nullptr;
    CCLabelBMFont* m_usersLabel = nullptr;
    CCLabelBMFont* m_inviteLabel = nullptr;
    bool m_sessionPage = false;

    bool init() override {
        if (!Popup::init(360.f, 260.f)) return false;
        this->setID("collab-popup"_spr);
        this->setTitle("Live Collab");

        auto& s = Session::get();
        m_sessionPage = s.role() != Session::Role::None;
        if (m_sessionPage) buildSessionPage();
        else buildHostPage();

        this->schedule(schedule_selector(CollabPopup::refresh), .25f);
        this->refresh(0.f);
        return true;
    }

    void buildHostPage() {
        auto info = makeText(
            "Build this level together with a friend!\n"
            "Online: you get a room code to send.\n"
            "Radmin: you send your Radmin IP.",
            "chatFont.fnt", .8f, 320.f
        );
        m_mainLayer->addChildAtPosition(info, Anchor::Center, { 0.f, 62.f });

        auto nameLabel = makeText("Cloudflare name", "goldFont.fnt", .5f, 120.f);
        m_mainLayer->addChildAtPosition(nameLabel, Anchor::Center, { -85.f, 20.f });
        m_nameInput = TextInput::create(150.f, "your-name");
        m_nameInput->setFilter("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-");
        m_nameInput->setMaxCharCount(40);
        m_nameInput->setString(Mod::get()->getSavedValue<std::string>("relay-name", ""));
        m_mainLayer->addChildAtPosition(m_nameInput, Anchor::Center, { 60.f, 20.f });

        auto portLabel = makeText("Port (Radmin)", "goldFont.fnt", .5f, 120.f);
        m_mainLayer->addChildAtPosition(portLabel, Anchor::Center, { -85.f, -10.f });
        m_portInput = TextInput::create(80.f, "7777");
        m_portInput->setCommonFilter(CommonFilter::Uint);
        m_portInput->setMaxCharCount(5);
        m_portInput->setString(std::to_string(Mod::get()->getSavedValue<int>("port", DEFAULT_PORT)));
        m_mainLayer->addChildAtPosition(m_portInput, Anchor::Center, { 25.f, -10.f });

        auto onlineBtn = makeButton("Host Online", "GJ_button_01.png", this, menu_selector(CollabPopup::onHostOnline), .8f);
        auto radminBtn = makeButton("Host (Radmin)", "GJ_button_04.png", this, menu_selector(CollabPopup::onHost), .8f);
        m_buttonMenu->addChildAtPosition(onlineBtn, Anchor::Bottom, { -80.f, 52.f });
        m_buttonMenu->addChildAtPosition(radminBtn, Anchor::Bottom, { 80.f, 52.f });

        auto& s = Session::get();
        bool showErr = s.status() == Session::Status::Idle && !s.statusText().empty();
        m_statusLabel = makeText(showErr ? s.statusText() : " ", "chatFont.fnt", .65f, 330.f);
        if (showErr) m_statusLabel->setColor({ 255, 120, 120 });
        m_mainLayer->addChildAtPosition(m_statusLabel, Anchor::Bottom, { 0.f, 18.f });
    }

    void buildSessionPage() {
        auto& s = Session::get();
        bool host = s.role() == Session::Role::Host;

        m_statusLabel = makeText(" ", "goldFont.fnt", .6f, 320.f);
        m_mainLayer->addChildAtPosition(m_statusLabel, Anchor::Center, { 0.f, 80.f });

        if (host) {
            m_inviteLabel = makeText(" ", "bigFont.fnt", .6f, 230.f);
            m_mainLayer->addChildAtPosition(m_inviteLabel, Anchor::Center, { -25.f, 48.f });
            auto copyBtn = makeButton("Copy", "GJ_button_01.png", this, menu_selector(CollabPopup::onCopy), .6f);
            m_buttonMenu->addChildAtPosition(copyBtn, Anchor::Center, { 140.f, 48.f });

            auto hint = makeText(
                "Send this to your friend. They go to\nCreate > Join Friend and type it in.",
                "chatFont.fnt", .7f, 320.f
            );
            m_mainLayer->addChildAtPosition(hint, Anchor::Center, { 0.f, 18.f });
        }

        m_usersLabel = makeText(" ", "chatFont.fnt", .75f, 320.f);
        m_mainLayer->addChildAtPosition(m_usersLabel, Anchor::Center, { 0.f, host ? -14.f : 20.f });

        auto logBtn = makeButton("Activity Log", "GJ_button_01.png", this, menu_selector(CollabPopup::onLog), .7f);
        auto stopBtn = makeButton(host ? "Stop Hosting" : "Leave", "GJ_button_06.png", this, menu_selector(CollabPopup::onStop), .7f);

        if (host) {
            m_buttonMenu->addChildAtPosition(logBtn, Anchor::Bottom, { -75.f, 35.f });
            m_buttonMenu->addChildAtPosition(stopBtn, Anchor::Bottom, { 80.f, 35.f });
        }
        else {
            auto resyncBtn = makeButton("Resync", "GJ_button_02.png", this, menu_selector(CollabPopup::onResync), .7f);
            m_buttonMenu->addChildAtPosition(logBtn, Anchor::Bottom, { -105.f, 35.f });
            m_buttonMenu->addChildAtPosition(resyncBtn, Anchor::Bottom, { 5.f, 35.f });
            m_buttonMenu->addChildAtPosition(stopBtn, Anchor::Bottom, { 105.f, 35.f });
        }
    }

    void refresh(float) {
        auto& s = Session::get();
        if (m_sessionPage && s.role() == Session::Role::None) {
            this->reopen(); // session ended (error or stopped): go back to the host page
            return;
        }
        if (m_inviteLabel) {
            m_inviteLabel->setString(s.hostAddress().empty() ? "..." : s.hostAddress().c_str());
            m_inviteLabel->setScale(.6f);
            if (m_inviteLabel->getScaledContentSize().width > 230.f) {
                m_inviteLabel->setScale(.6f * 230.f / m_inviteLabel->getScaledContentSize().width);
            }
        }
        if (m_usersLabel) {
            std::string users = "In this level: ";
            auto const& list = s.users();
            if (list.empty()) users += "just you";
            for (size_t i = 0; i < list.size(); i++) {
                if (i) users += ", ";
                users += list[i];
            }
            m_usersLabel->setString(users.c_str());
            m_usersLabel->setScale(.75f);
            if (m_usersLabel->getScaledContentSize().width > 300.f) {
                m_usersLabel->setScale(.75f * 300.f / m_usersLabel->getScaledContentSize().width);
            }
        }
        if (m_statusLabel && s.role() != Session::Role::None) {
            m_statusLabel->setString(s.statusText().c_str());
            m_statusLabel->setScale(.6f);
            if (m_statusLabel->getScaledContentSize().width > 300.f) {
                m_statusLabel->setScale(.6f * 300.f / m_statusLabel->getScaledContentSize().width);
            }
        }
    }

    void reopen() {
        this->onClose(nullptr);
        if (auto p = CollabPopup::create()) p->show();
    }

    void onHost(CCObject*) {
        int port = DEFAULT_PORT;
        if (m_portInput && !m_portInput->getString().empty()) {
            port = std::atoi(m_portInput->getString().c_str());
        }
        if (port <= 0 || port > 65535) port = DEFAULT_PORT;
        Mod::get()->setSavedValue<int>("port", port);

        std::string err;
        if (!Session::get().startHost(static_cast<uint16_t>(port), err)) {
            m_statusLabel->setString(("Couldn't host: " + err).c_str());
            m_statusLabel->setColor({ 255, 120, 120 });
            m_statusLabel->setScale(.65f);
            if (m_statusLabel->getScaledContentSize().width > 310.f) {
                m_statusLabel->setScale(.65f * 310.f / m_statusLabel->getScaledContentSize().width);
            }
            return;
        }
        this->reopen();
    }

    void onHostOnline(CCObject*) {
        std::string name = m_nameInput ? m_nameInput->getString() : "";
        std::string err;
        if (!Session::get().startHostOnline(name, err)) {
            m_statusLabel->setString(err.c_str());
            m_statusLabel->setColor({ 255, 120, 120 });
            m_statusLabel->setScale(.65f);
            if (m_statusLabel->getScaledContentSize().width > 330.f) {
                m_statusLabel->setScale(.65f * 330.f / m_statusLabel->getScaledContentSize().width);
            }
            return;
        }
        std::string saved = name;
        for (auto& c : saved) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        Mod::get()->setSavedValue<std::string>("relay-name", saved);
        this->reopen();
    }

    void onCopy(CCObject*) {
        auto const& addr = Session::get().hostAddress();
        if (addr.empty()) return;
        geode::utils::clipboard::write(addr);
        Notification::create("Copied!", NotificationIcon::Success, .8f)->show();
    }

    void onLog(CCObject*) {
        if (auto p = LogPopup::create()) p->show();
    }

    void onResync(CCObject*) {
        Session::get().requestResync();
        this->onClose(nullptr);
    }

    void onStop(CCObject*) {
        bool host = Session::get().role() == Session::Role::Host;
        createQuickPopup(
            host ? "Stop Hosting?" : "Leave?",
            host ? "Your friend will be <cr>disconnected</c>. Everything built so far stays in your level."
                 : "You'll stop seeing your friend's changes. Your copy of the level stays in <cy>My Levels</c>.",
            "Cancel", host ? "Stop" : "Leave",
            [this](FLAlertLayer*, bool yes) {
                if (!yes) return;
                Session::get().stop();
                this->onClose(nullptr);
            }
        );
    }

public:
    static CollabPopup* create() {
        auto ret = new CollabPopup();
        if (ret->init()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

// ================================================================== join popup (Create menu)

class JoinPopup : public geode::Popup {
protected:
    TextInput* m_ipInput = nullptr;
    TextInput* m_portInput = nullptr;
    CCLabelBMFont* m_statusLabel = nullptr;

    bool init() override {
        if (!Popup::init(340.f, 240.f)) return false;
        this->setID("join-popup"_spr);
        this->setTitle("Join Friend");

        auto info = makeText(
            "Type your friend's invite (like name/ABC123)\nor their Radmin IP (starts with 26.)",
            "chatFont.fnt", .8f, 300.f
        );
        m_mainLayer->addChildAtPosition(info, Anchor::Center, { 0.f, 62.f });

        m_ipInput = TextInput::create(200.f, "name/ABC123");
        m_ipInput->setFilter("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789./-");
        m_ipInput->setMaxCharCount(60);
        m_ipInput->setString(Mod::get()->getSavedValue<std::string>("last-ip", ""));
        m_mainLayer->addChildAtPosition(m_ipInput, Anchor::Center, { -35.f, 25.f });

        m_portInput = TextInput::create(70.f, "7777");
        m_portInput->setCommonFilter(CommonFilter::Uint);
        m_portInput->setMaxCharCount(5);
        m_portInput->setString(std::to_string(Mod::get()->getSavedValue<int>("port", DEFAULT_PORT)));
        m_mainLayer->addChildAtPosition(m_portInput, Anchor::Center, { 110.f, 25.f });

        auto note = makeText(
            "This makes a new level in My Levels\nwith your friend's build in it.",
            "chatFont.fnt", .65f, 300.f
        );
        note->setOpacity(190);
        m_mainLayer->addChildAtPosition(note, Anchor::Center, { 0.f, -15.f });

        auto joinBtn = makeButton("Join", "GJ_button_01.png", this, menu_selector(JoinPopup::onJoin), .9f);
        m_buttonMenu->addChildAtPosition(joinBtn, Anchor::Bottom, { 0.f, 52.f });

        m_statusLabel = makeText(" ", "chatFont.fnt", .65f, 310.f);
        m_mainLayer->addChildAtPosition(m_statusLabel, Anchor::Bottom, { 0.f, 18.f });

        this->schedule(schedule_selector(JoinPopup::refresh), .2f);
        return true;
    }

    void setStatus(std::string const& text, ccColor3B color) {
        m_statusLabel->setString(text.c_str());
        m_statusLabel->setColor(color);
        m_statusLabel->setScale(.65f);
        if (m_statusLabel->getScaledContentSize().width > 310.f) {
            m_statusLabel->setScale(.65f * 310.f / m_statusLabel->getScaledContentSize().width);
        }
    }

    void refresh(float) {
        auto& s = Session::get();
        if (s.role() == Session::Role::Client) {
            setStatus(s.statusText(), { 255, 255, 255 });
        }
        else if (s.status() == Session::Status::Idle && !s.statusText().empty()) {
            setStatus(s.statusText(), { 255, 120, 120 });
        }
    }

    void onJoin(CCObject*) {
        auto& s = Session::get();
        if (s.role() == Session::Role::Client && s.status() != Session::Status::Idle) return;

        std::string ip = m_ipInput->getString();
        while (!ip.empty() && ip.back() == ' ') ip.pop_back();
        int port = m_portInput->getString().empty() ? DEFAULT_PORT : std::atoi(m_portInput->getString().c_str());
        if (port <= 0 || port > 65535) port = DEFAULT_PORT;
        if (ip.empty()) {
            setStatus("Type the IP first!", { 255, 120, 120 });
            return;
        }
        Mod::get()->setSavedValue<std::string>("last-ip", ip);
        Mod::get()->setSavedValue<int>("port", port);

        // an IP address (only digits and dots) = Radmin, anything else = online invite
        bool isIp = ip.find_first_not_of("0123456789.") == std::string::npos;
        std::string err;
        bool ok = isIp ? s.startJoin(ip, static_cast<uint16_t>(port), err) : s.startJoinOnline(ip, err);
        if (!ok) setStatus(err, { 255, 120, 120 });
    }

    void onClose(CCObject* sender) override {
        // closing the window while still connecting cancels the join
        auto& s = Session::get();
        if (s.role() == Session::Role::Client && s.status() != Session::Status::Live) s.stop();
        Popup::onClose(sender);
    }

public:
    static JoinPopup* create() {
        auto ret = new JoinPopup();
        if (ret->init()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

// ================================================================== on-screen activity feed (editor)

class CollabFeed : public CCNode {
public:
    static inline CollabFeed* s_current = nullptr;

    static CollabFeed* create() {
        auto ret = new CollabFeed();
        if (ret->init()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    bool init() override {
        if (!CCNode::init()) return false;
        this->setID("activity-feed"_spr);
        m_status = CCLabelBMFont::create(" ", "goldFont.fnt");
        m_status->setAnchorPoint({ 0.f, 1.f });
        m_status->setScale(.45f);
        this->addChild(m_status);
        this->schedule(schedule_selector(CollabFeed::tick), .25f);
        this->tick(0.f);
        return true;
    }

    void onEnter() override {
        CCNode::onEnter();
        s_current = this;
    }

    void onExit() override {
        if (s_current == this) s_current = nullptr;
        CCNode::onExit();
    }

    void push(LogEntry const& e) {
        auto row = CCNodeRGBA::create();
        auto label = CCLabelBMFont::create(lineFor(e, false).c_str(), "chatFont.fnt");
        label->setAnchorPoint({ 0.f, .5f });
        label->setScale(.55f);
        if (label->getScaledContentSize().width > 260.f) {
            label->setScale(.55f * 260.f / label->getScaledContentSize().width);
        }
        label->setColor(colorFor(e.kind));

        auto size = label->getScaledContentSize();
        auto bg = CCLayerColor::create({ 0, 0, 0, 110 }, size.width + 8.f, 12.f);
        bg->setPosition({ -4.f, -6.f });
        row->addChild(bg, -1);
        row->addChild(label);

        row->setCascadeOpacityEnabled(true);
        row->runAction(CCSequence::create(
            CCDelayTime::create(8.f),
            CCFadeOut::create(1.f),
            CCRemoveSelf::create(),
            nullptr
        ));
        this->addChild(row);
        m_rows.push_back(row);
        while (m_rows.size() > 5) {
            m_rows.front()->removeFromParent();
            m_rows.erase(m_rows.begin());
        }
        layout();
    }

private:
    CCLabelBMFont* m_status = nullptr;
    std::vector<Ref<CCNode>> m_rows;

    void layout() {
        // drop rows that already faded out
        std::erase_if(m_rows, [](Ref<CCNode> const& r) { return r->getParent() == nullptr; });
        float y = -16.f;
        for (auto it = m_rows.rbegin(); it != m_rows.rend(); ++it) {
            (*it)->setPosition({ 4.f, y });
            y -= 13.f;
        }
    }

    void tick(float) {
        auto& s = Session::get();
        if (s.role() == Session::Role::None) {
            m_status->setVisible(false);
        }
        else {
            m_status->setVisible(true);
            auto n = s.users().size();
            std::string text = (s.role() == Session::Role::Host ? "Collab: hosting" : "Collab: connected");
            text += n > 1 ? fmt::format(" - {} online", n) : std::string(" - waiting for friend");
            m_status->setString(text.c_str());
        }
        layout();
    }
};

// ================================================================== hooks

class $modify(CollabEditorUI, EditorUI) {
    bool init(LevelEditorLayer* editor) {
        if (!EditorUI::init(editor)) return false;

        auto winSize = CCDirector::get()->getWinSize();

        auto spr = CircleButtonSprite::createWithSpriteFrameName(
            "accountBtn_friends_001.png", .9f, CircleBaseColor::Green, CircleBaseSize::Small
        );
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(CollabEditorUI::onCollab));
        btn->setID("collab-button"_spr);

        // sits next to undo / redo / delete if Node IDs is installed, otherwise just below them
        if (auto undoMenu = this->getChildByID("undo-menu")) {
            undoMenu->addChild(btn);
            undoMenu->updateLayout();
        }
        else {
            auto menu = CCMenu::create();
            menu->setID("collab-menu"_spr);
            menu->setPosition({ 30.f, winSize.height - 68.f });
            menu->addChild(btn);
            this->addChild(menu, 10);
        }

        auto feed = CollabFeed::create();
        feed->setPosition({ 6.f, winSize.height - 88.f });
        this->addChild(feed, 100);
        return true;
    }

    void onCollab(CCObject*) {
        if (auto p = CollabPopup::create()) p->show();
    }
};

class $modify(CollabCreatorLayer, CreatorLayer) {
    bool init() {
        if (!CreatorLayer::init()) return false;
        auto winSize = CCDirector::get()->getWinSize();

        auto spr = ButtonSprite::create("Join Friend", "goldFont.fnt", "GJ_button_01.png", .7f);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(CollabCreatorLayer::onJoinFriend));
        btn->setID("join-friend-button"_spr);

        auto menu = CCMenu::create();
        menu->setID("collab-menu"_spr);
        menu->setPosition({ winSize.width - 70.f, 28.f });
        menu->addChild(btn);
        this->addChild(menu, 10);
        return true;
    }

    void onJoinFriend(CCObject*) {
        if (auto p = JoinPopup::create()) p->show();
    }
};

// ================================================================== startup

class CollabTicker : public CCObject {
public:
    void update(float dt) override {
        Session::get().update(dt);
    }
};

$on_game(Loaded) {
    auto ticker = new CollabTicker(); // lives for the whole game
    CCDirector::get()->getScheduler()->scheduleUpdateForTarget(ticker, 0, false);

    Session::get().onLog = [](LogEntry const& e) {
        if (CollabFeed::s_current) CollabFeed::s_current->push(e);
    };
}
