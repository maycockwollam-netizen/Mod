// ui_chat.cpp — Bảng điều khiển 3 tab (Chat AI Map / Cài đặt AI / Bot 2 tia).
// Geode v6 không đóng gói ImGui -> dùng UI native Geode (geode::ui) + font
// Roboto-Regular.ttf (getResourcesDir) hiển thị tiếng Việt có dấu.
// Kết quả /chat -> queueInMainThread -> LevelEditorLayer::createObjectsFromString.
#include "ui_chat.hpp"
#include "ai_client.hpp"
#include "spawner.hpp"

#include <Geode/Geode.hpp>
#include <algorithm>
#include <Geode/ui/Button.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/binding/LevelEditorLayer.hpp>

using namespace geode::prelude;

namespace gd_composer {

bool g_bot_enabled = false;
bool g_bot_debug = false;
float g_wave_sensitivity = 1.0f;

static std::string s_prompt   = "Tao Extreme Demon 120 giay";
static std::string s_provider = "openrouter";
static std::string s_api_key;
static std::string s_model;
static std::string s_theme    = "dark_blue";
static std::string s_log      = "Chat AI san sang.\n";
static std::string s_status   = "Chua test";

static gd_mod_net::AiClient& client() { static gd_mod_net::AiClient c; return c; }

// ------------------------------------------------------------------ //
static void applyChatResult(gd_mod_net::BackendChatResult const& r) {
    if (!r.ok) { s_log += "X Loi: " + r.error + "\n"; return; }
    s_log += "OK " + r.reply_vi + "\n";
    auto* ed = LevelEditorLayer::get();
    if (!ed) return;
    matjson::Value doc;
    doc["objects"] = r.objects;
    doc["triggers"] = r.triggers;
    auto root = gd_json::from_matjson(doc);
    auto level = gd_logics::SpawnLevel::from_json(root);
    ed->createObjectsFromString(level.to_gd_string(), false, true);
}

static void sendChat() {
    s_log += "-> " + s_prompt + "\n";
    client().chat(s_prompt, 0.0, s_theme, [](gd_mod_net::BackendChatResult r) {
        queueInMainThread([r] { applyChatResult(r); });
    });
}

static void saveAndTest() {
    matjson::Value body;
    body["provider"] = s_provider;
    body["api_key"] = s_api_key;
    body["model"] = s_model;
    client().postConfig(body, [body](matjson::Value, std::string err) {
        if (!err.empty()) { queueInMainThread([err] { s_status = err; }); return; }
        client().testConfig(body, [](gd_mod_net::BackendTestResult t) {
            queueInMainThread([t] {
                s_status = t.ok
                    ? ("Ket noi OK: " + t.provider + " / " + t.model)
                    : ("That bai: " + t.error);
            });
        });
    });
}

namespace {
geode::TextInput* makeInput(float w, std::string ph, std::string const& val) {
    auto i = geode::TextInput::create(w, ph, "bigFont.fnt");
    i->setString(val);
    return i;
}
CCLabelTTF* makeLabel(std::string t, float sz, ccColor3B c = {255,255,255}) {
    auto l = CCLabelTTF::create(t.c_str(), "Roboto-Regular.ttf", sz);
    l->setColor(c);
    return l;
}
}  // namespace

// ------------------------------------------------------------------ //
void toggleUI() {
    auto scene = CCDirector::get()->getRunningScene();
    if (!scene) return;
    float winW = CCDirector::get()->getWinSize().width;
    float winH = CCDirector::get()->getWinSize().height;

    auto layer = CCLayerColor::create({0, 0, 0, 150});
    layer->setContentSize({winW, winH});
    layer->setID("gd_composer_ui");

    auto tabChat = CCLayer::create();
    auto tabSet  = CCLayer::create();
    auto tabBot  = CCLayer::create();
    layer->addChild(tabChat, 5);
    layer->addChild(tabSet, 5);
    layer->addChild(tabBot, 5);
    auto showTab = [=](int n) {
        tabChat->setVisible(n == 0);
        tabSet->setVisible(n == 1);
        tabBot->setVisible(n == 2);
    };
    showTab(0);

    auto cx = winW / 2;

    // Tab buttons
    auto t1 = geode::Button::createWithLabel("Chat AI Map", "goldFont.fnt", [showTab](geode::Button*) { showTab(0); });
    t1->setPosition({cx - 160.f, winH - 40.f});
    layer->addChild(t1);
    auto t2 = geode::Button::createWithLabel("Cai dat AI", "goldFont.fnt", [showTab](geode::Button*) { showTab(1); });
    t2->setPosition({cx, winH - 40.f});
    layer->addChild(t2);
    auto t3 = geode::Button::createWithLabel("Bot 2 Tia", "goldFont.fnt", [showTab](geode::Button*) { showTab(2); });
    t3->setPosition({cx + 160.f, winH - 40.f});
    layer->addChild(t3);

    // --- Chat ---
    auto prompt = makeInput(360.f, "Nhap prompt...", s_prompt);
    prompt->setPosition({cx, winH - 130.f});
    tabChat->addChild(prompt);
    auto logLabel = makeLabel(s_log, 11.f, {200,255,200});
    logLabel->setPosition({cx, winH - 260.f});
    logLabel->setAnchorPoint({0.5f, 1.f});
    logLabel->setDimensions({420.f, 320.f});
    tabChat->addChild(logLabel);
    auto sendBtn = geode::Button::createWithLabel("Gui", "goldFont.fnt", [prompt, logLabel](geode::Button*) {
        s_prompt = prompt->getString();
        sendChat();
        logLabel->setString(s_log.c_str());
    });
    sendBtn->setPosition({cx, winH - 360.f});
    tabChat->addChild(sendBtn);

    // --- Settings ---
    auto prov = makeInput(280.f, "Provider (openrouter...)", s_provider);
    prov->setPosition({cx, winH - 140.f});
    tabSet->addChild(prov);
    auto key = makeInput(280.f, "API Key", s_api_key);
    key->setPasswordMode(true);
    key->setPosition({cx, winH - 190.f});
    tabSet->addChild(key);
    auto model = makeInput(280.f, "Model", s_model);
    model->setPosition({cx, winH - 240.f});
    tabSet->addChild(model);
    auto statusLabel = makeLabel(s_status, 12.f, {150,220,255});
    statusLabel->setPosition({cx, winH - 290.f});
    tabSet->addChild(statusLabel);
    auto saveBtn = geode::Button::createWithLabel("Luu & Test ket noi", "goldFont.fnt", [prov, key, model, statusLabel](geode::Button*) {
        s_provider = prov->getString();
        s_api_key  = key->getString();
        s_model    = model->getString();
        saveAndTest();
        statusLabel->setString(s_status.c_str());
    });
    saveBtn->setPosition({cx, winH - 360.f});
    tabSet->addChild(saveBtn);

    // --- Bot ---
    auto botTgl = geode::Button::createWithLabel("Bot: BẬT/TẮT", "goldFont.fnt", [](geode::Button*) { g_bot_enabled = !g_bot_enabled; });
    botTgl->setPosition({cx, winH - 140.f});
    tabBot->addChild(botTgl);
    auto rayTgl = geode::Button::createWithLabel("Vẽ tia debug", "goldFont.fnt", [](geode::Button*) { g_bot_debug = !g_bot_debug; });
    rayTgl->setPosition({cx, winH - 200.f});
    tabBot->addChild(rayTgl);
    auto sensDown = geode::Button::createWithLabel("Độ nhạy -", "goldFont.fnt", [](geode::Button*) { g_wave_sensitivity = std::max(0.5f, g_wave_sensitivity - 0.1f); });
    sensDown->setPosition({cx - 80.f, winH - 260.f});
    tabBot->addChild(sensDown);
    auto sensUp = geode::Button::createWithLabel("Độ nhạy +", "goldFont.fnt", [](geode::Button*) { g_wave_sensitivity = std::min(2.0f, g_wave_sensitivity + 0.1f); });
    sensUp->setPosition({cx + 80.f, winH - 260.f});
    tabBot->addChild(sensUp);

    // Close
    auto close = geode::Button::createWithSpriteFrameName("GJ_closeBtn_001.png", [layer](geode::Button*) { layer->removeFromParent(); });
    close->setPosition({winW - 24.f, winH - 24.f});
    layer->addChild(close);

    scene->addChild(layer, 100);
}

}  // namespace gd_composer
