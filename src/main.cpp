// main.cpp — GD Composer mod entry.
//   - Auto-launch backend (CreateProcess, CREATE_NO_WINDOW) từ getResourcesDir().
//   - Bot 2 ĐƯỜNG CONG VẬT LÝ trên PlayLayer: đọc vật cản thật (getObjectRect,
//     phân loại Hazard/Solid/Orb/Portal), mô phỏng quỹ đạo Giữ/Thả bằng
//     predictTrajectory -> shouldHoldButton; vẽ 2 đường cong + khung hitbox.
#include <Geode/Geode.hpp>
#include <Geode/Modify.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <Geode/binding/GJBaseGameLayer.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <Geode/binding/GameObject.hpp>
#include <Geode/ui/Button.hpp>
#include <Geode/binding/EditorUI.hpp>
#include <Geode/binding/LevelEditorLayer.hpp>
#include <Geode/utils/cocos.hpp>            // CCArrayExt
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
bool isHazardId(int id) { return id == 1 || id == 2 || id == 3; }
bool isPortalId(int id) {
    return id == 12 || id == 13 || id == 14 || id == 15 ||
           id == 16 || id == 17 || id == 18 || id == 99;
}
bool isOrbId(int id) {
    // yellow/pink/... orb (heuristic — chỉnh khi test trong GD)
    return id == 1022 || id == 1292 || id == 1331 || id == 1759 || id == 1904;
}
gd_logics::PlayerMode toMode(PlayerObject* p) {
    if (p->m_isDart) return gd_logics::PlayerMode::Wave;
    if (p->m_isShip) return gd_logics::PlayerMode::Ship;
    if (p->m_isBird) return gd_logics::PlayerMode::UFO;   // UFO = bird flag
    if (p->m_isBall) return gd_logics::PlayerMode::Ball;
    return gd_logics::PlayerMode::Cube;
}
}  // namespace

static CCDrawNode* s_rays = nullptr;

class $modify(PlayLayer) {
    struct Fields {
        bool m_botHeld = false;
        int m_lastToggleFrame = -1000;   // cho min_toggle_ms (CPS)
        std::vector<gd_logics::Obstacle> m_obs;
        std::vector<gd_logics::Vec2> m_holdPts;
        std::vector<gd_logics::Vec2> m_relPts;
        bool m_holdHazard = false, m_relHazard = false;
    };

    void update(float dt) {
        PlayLayer::update(dt);
        auto* player = this->m_player1;
        if (!player) return;
        auto pos = player->getPosition();

        gd_logics::PlayerState st;
        st.pos = {pos.x, pos.y};
        st.vy = 0.f;
        st.mode = toMode(player);
        st.speed = 1.0f;
        st.is_mini = false;
        st.radius = 8.f;
        st.lookahead = 500.f;

        // Đọc vật cản thật từ level trong tầm nhìn.
        m_fields->m_obs.clear();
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
                else if (isOrbId(o->m_objectID)) t = gd_logics::ObstacleType::Orb;
                m_fields->m_obs.push_back(gd_logics::Obstacle{
                    {r.getMinX(), r.getMinY(), r.getMaxX(), r.getMaxY()}, t});
            }
        }

        // Mô phỏng 2 nhánh + quyết định.
        auto ht = gd_logics::predictTrajectory(st, true, m_fields->m_obs);
        auto rt = gd_logics::predictTrajectory(st, false, m_fields->m_obs);
        m_fields->m_holdPts = ht.points;
        m_fields->m_relPts = rt.points;
        m_fields->m_holdHazard = ht.hit.hit && ht.hit.type == gd_logics::ObstacleType::Hazard;
        m_fields->m_relHazard = rt.hit.hit && rt.hit.type == gd_logics::ObstacleType::Hazard;

        if (!gd_composer::g_bot_enabled) return;

        bool hold = gd_logics::shouldHoldButton(st, m_fields->m_obs, m_fields->m_botHeld);
        if (hold != m_fields->m_botHeld) {
            if (hold && !m_fields->m_botHeld) player->pushButton(PlayerButton::Jump);
            else if (!hold && m_fields->m_botHeld) player->releaseButton(PlayerButton::Jump);
            m_fields->m_botHeld = hold;
        }
    }

    void draw() {
        PlayLayer::draw();
        if (!gd_composer::g_bot_debug) {
            if (s_rays) { s_rays->removeFromParent(); s_rays = nullptr; }
            return;
        }
        if (!s_rays) { s_rays = CCDrawNode::create(); this->addChild(s_rays, 80); }
        s_rays->clear();

        auto polyline = [this](std::vector<gd_logics::Vec2> const& pts, ccColor4F c) {
            for (std::size_t i = 0; i + 1 < pts.size(); ++i)
                s_rays->drawSegment({pts[i].x, pts[i].y}, {pts[i + 1].x, pts[i + 1].y}, 1.f, c);
        };
        // 2 đường cong dự đoán: xanh lá, đỏ nếu nhánh đâm Hazard.
        polyline(m_fields->m_holdPts, m_fields->m_holdHazard ? ccColor4F{1,0,0,1} : ccColor4F{0,1,0,1});
        ccColor4F relc = {0,1,0,0.6f};
        if (m_fields->m_relHazard) relc = {1,0,0,0.6f};
        polyline(m_fields->m_relPts, relc);

        // Khung hitbox các vật cản gần: đỏ = Hazard, xanh dương = Orb/Portal.
        auto box = [this](gd_logics::AABB const& b, ccColor4F c) {
            float x0=b.xmin,x1=b.xmax,y0=b.ymin,y1=b.ymax;
            s_rays->drawSegment({x0,y0},{x1,y0},1.f,c);
            s_rays->drawSegment({x1,y0},{x1,y1},1.f,c);
            s_rays->drawSegment({x1,y1},{x0,y1},1.f,c);
            s_rays->drawSegment({x0,y1},{x0,y0},1.f,c);
        };
        for (auto const& o : m_fields->m_obs) {
            ccColor4F c = {1,0,0,1};                      // hazard đỏ
            if (o.type == gd_logics::ObstacleType::Orb || o.type == gd_logics::ObstacleType::Portal)
                c = {0,0.5f,1,1};                        // orb/portal xanh dương
            else if (o.type == gd_logics::ObstacleType::Solid)
                c = {0.6f,0.6f,0.6f,1};
            box(o.box, c);
        }
    }
};

// Nút Editor mở/đóng bảng điều khiển
class $modify(EditorUI) {
    bool init(LevelEditorLayer* ed) {
        if (!EditorUI::init(ed)) return false;
        auto btn = geode::Button::createWithSpriteFrameName("GJ_completesIcon_001.png",
            [](geode::Button*) { gd_composer::toggleUI(); });
        btn->setPosition({40.f, 40.f});
        btn->setScale(0.8f);
        this->addChild(btn, 90);
        return true;
    }
};
