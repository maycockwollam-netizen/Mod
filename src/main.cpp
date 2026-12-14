// main.cpp — GD Composer mod entry.
//   - Auto-launch backend (CreateProcess, CREATE_NO_WINDOW) từ getResourcesDir().
//   - Bot 2 tia trên PlayLayer: đọc vật cản thật từ m_objects (getObjectRect),
//     phân loại Hazard/Solid/Portal, dùng raycast_bot; vẽ tia debug màu theo
//     nguy hiểm (đỏ khi Hazard).
#include <Geode/Geode.hpp>
#include <Geode/Modify.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <Geode/binding/GJBaseGameLayer.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <Geode/binding/GameObject.hpp>
#include <Geode/utils/cocos.hpp>            // CCArrayExt
#include <Geode/cocos/draw_nodes/CCDrawNode.h>
#include <Geode/ui/Button.hpp>
#include <Geode/binding/EditorUI.hpp>

#include <cmath>
#include <vector>

#include "raycast_bot.hpp"
#include "ui_chat.hpp"

using namespace geode::prelude;

#ifdef _WIN32
#include <windows.h>
static PROCESS_INFORMATION s_backendProc{};
static bool isAlive(PROCESS_INFORMATION const& p) {
    DWORD code = 0;
    return p.hProcess && GetExitCodeProcess(p.hProcess, &code) && code == STILL_ACTIVE;
}
static void terminateBackend() {
    if (s_backendProc.hProcess && isAlive(s_backendProc))
        TerminateProcess(s_backendProc.hProcess, 0);
    if (s_backendProc.hProcess) CloseHandle(s_backendProc.hProcess);
    if (s_backendProc.hThread)  CloseHandle(s_backendProc.hThread);
    s_backendProc = {};
}
static void launchBackend() {
    if (isAlive(s_backendProc)) return;
    auto mod = Mod::get();
    std::string resS = mod->getResourcesDir().string();
    std::string runS = (mod->getSaveDir() / "backend").string();
    auto tryLaunch = [&](std::string const& py) {
        std::string cmd = py + " \"" + resS + "\\_bootstrap.py\" \"" + resS +
                          "\" \"" + runS + "\"";
        std::vector<char> buf(cmd.begin(), cmd.end());
        buf.push_back(0);
        STARTUPINFOA si{}; si.cb = sizeof(si);
        return CreateProcessA(nullptr, buf.data(), nullptr, nullptr, FALSE,
                              CREATE_NO_WINDOW, nullptr, resS.c_str(), &si,
                              &s_backendProc) != 0;
    };
    if (!tryLaunch("pythonw ") && !tryLaunch("python "))
        log::info("GDComposer: pythonw/python khong tim thay");
}
#endif

$on_mod(Loaded) {
#ifdef _WIN32
    launchBackend();
#endif
}

namespace {
// Phân loại object id -> loại vật cản.
bool isHazardId(int id) { return id == 1 || id == 2 || id == 3; }
bool isPortalId(int id) {
    // cube/ship/ball/ufo/wave/robot/spider/swing portal
    return id == 12 || id == 13 || id == 14 || id == 15 ||
           id == 16 || id == 17 || id == 18 || id == 99;
}
}  // namespace

static CCDrawNode* s_rays = nullptr;

class $modify(PlayLayer) {
    struct Fields {
        bool m_botHeld = false;
        gd_logics::ObstacleType m_upType = gd_logics::ObstacleType::None;
        gd_logics::ObstacleType m_downType = gd_logics::ObstacleType::None;
    };

    void update(float dt) {
        PlayLayer::update(dt);
        if (!gd_composer::g_bot_enabled) return;
        auto* player = this->m_player1;
        if (!player) return;
        auto pos = player->getPosition();

        gd_logics::BotMode mode = gd_logics::BotMode::Cube;
        if (player->m_isShip) mode = gd_logics::BotMode::Ship;
        if (player->m_isDart) mode = gd_logics::BotMode::Wave;

        // Đọc vật cản thật từ level trong tầm nhìn [px-30, px+500].
        std::vector<gd_logics::Obstacle> obs;
        if (this->m_objects) {
            for (GameObject* o : CCArrayExt<GameObject*>(this->m_objects)) {
                if (!o || o->m_isNoTouch || o->m_isDecoration || o->m_isDecoration2)
                    continue;
                auto r = o->getObjectRect();
                if (r.size.width <= 0.f || r.size.height <= 0.f) continue;
                if (r.getMaxX() < pos.x - 30.f || r.getMinX() > pos.x + 500.f)
                    continue;
                gd_logics::ObstacleType t = gd_logics::ObstacleType::Solid;
                if (isHazardId(o->m_objectID)) t = gd_logics::ObstacleType::Hazard;
                else if (isPortalId(o->m_objectID)) t = gd_logics::ObstacleType::Portal;
                obs.push_back(gd_logics::Obstacle{
                    {r.getMinX(), r.getMinY(), r.getMaxX(), r.getMaxY()}, t});
            }
        }

        auto scan = gd_logics::scan_dual_rays({pos.x, pos.y}, obs, 400.0f);
        bool hold = gd_logics::shouldHoldButton(mode, scan, m_fields->m_botHeld, gd_composer::g_wave_sensitivity);
        if (hold && !m_fields->m_botHeld) player->pushButton(PlayerButton::Jump);
        else if (!hold && m_fields->m_botHeld) player->releaseButton(PlayerButton::Jump);
        m_fields->m_botHeld = hold;
        m_fields->m_upType = scan.type_up;
        m_fields->m_downType = scan.type_down;
    }

    void draw() {
        PlayLayer::draw();
        if (!gd_composer::g_bot_debug) {
            if (s_rays) { s_rays->removeFromParent(); s_rays = nullptr; }
            return;
        }
        auto* player = this->m_player1;
        if (!player) return;
        auto pos = player->getPosition();
        if (!s_rays) { s_rays = CCDrawNode::create(); this->addChild(s_rays, 80); }
        s_rays->clear();
        float L = 220.f, a = 0.785398f, dx = std::cos(a) * L, dy = std::sin(a) * L;
        ccColor4F green = {0, 1, 0, 1};
        ccColor4F red = {1, 0, 0, 1};
        auto col = [&](gd_logics::ObstacleType t) {
            return t == gd_logics::ObstacleType::Hazard ? red : green;
        };
        s_rays->drawSegment({pos.x, pos.y}, {pos.x + dx, pos.y + dy}, 1.f,
                            col(m_fields->m_upType));
        s_rays->drawSegment({pos.x, pos.y}, {pos.x + dx, pos.y - dy}, 1.f,
                            col(m_fields->m_downType));
    }
};

// ------------------------------------------------------------------ //
// Nút Editor mở/đóng bảng điều khiển
// ------------------------------------------------------------------ //
class $modify(EditorUI) {
    bool init(LevelEditorLayer* ed) {
        if (!EditorUI::init(ed)) return false;
        auto btn = geode::Button::createWithSpriteFrameName(
            "GJ_completesIcon_001.png",
            [](geode::Button*) { gd_composer::toggleUI(); });
        btn->setPosition({40.f, 40.f});
        btn->setScale(0.8f);
        this->addChild(btn, 90);
        return true;
    }
};
