// main.cpp — GD Composer mod entry.
//   - Auto-launch backend (CreateProcess, CREATE_NO_WINDOW) từ getResourcesDir().
//   - Bot 2 tia trên PlayLayer (raycast_bot), vẽ tia debug bằng CCDrawNode.
#include <Geode/Geode.hpp>
#include <Geode/Modify.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <Geode/binding/GJBaseGameLayer.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <Geode/cocos/draw_nodes/CCDrawNode.h>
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
    if (s_backendProc.hProcess && isAlive(s_backendProc)) TerminateProcess(s_backendProc.hProcess, 0);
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
        std::string cmd = py + " \"" + resS + "\\_bootstrap.py\" \"" + resS + "\" \"" + runS + "\"";
        std::vector<char> buf(cmd.begin(), cmd.end());
        buf.push_back(0);
        STARTUPINFOA si{}; si.cb = sizeof(si);
        return CreateProcessA(nullptr, buf.data(), nullptr, nullptr, FALSE,
                              CREATE_NO_WINDOW, nullptr, resS.c_str(), &si, &s_backendProc) != 0;
    };
    if (!tryLaunch("pythonw ") && !tryLaunch("python ")) {
        log::info("GDComposer: pythonw/python khong tim thay");
    }
}
#endif

$on_mod(Loaded) {
#ifdef _WIN32
    launchBackend();
#endif
}

// Dọn process khi GD thoát (best-effort; nếu event Unloaded không dùng được thì
// OS tự dọn backend cũng OK vì ta tạo bằng CREATE_NO_WINDOW + cùng phiên).
static CCDrawNode* s_rays = nullptr;

class $modify(PlayLayer) {
    struct Fields {
        bool m_botHeld = false;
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
        std::vector<gd_logics::Obstacle> obs;  // feed hitbox level thật = bước tiếp theo
        auto scan = gd_logics::scan_dual_rays({pos.x, pos.y}, obs, 400.0f);
        bool hold = gd_logics::shouldHoldButton(mode, scan, m_fields->m_botHeld, 1.0f);
        if (hold && !m_fields->m_botHeld) player->pushButton(PlayerButton::Jump);
        else if (!hold && m_fields->m_botHeld) player->releaseButton(PlayerButton::Jump);
        m_fields->m_botHeld = hold;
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
        s_rays->drawSegment({pos.x, pos.y}, {pos.x + dx, pos.y + dy}, 1.f, {0, 1, 0, 1});
        s_rays->drawSegment({pos.x, pos.y}, {pos.x + dx, pos.y - dy}, 1.f, {0, 1, 0, 1});
    }
};
