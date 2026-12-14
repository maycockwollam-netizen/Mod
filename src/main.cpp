// main.cpp — GD Formula Bot (thuần C++, 2 đường cong vật lý).
// PlayLayer: đọc m_objects, phân loại Hazard/Solid/Orb/Portal (gravity/speed/
// size), mô phỏng 2 nhánh Giữ/Thả bằng predictTrajectory -> shouldHoldButton,
// chống rung Wave (giới hạn CPS), vẽ 2 đường cong + khung hitbox.
// PauseLayer: nút bật/tắt nhanh trên màn hình Pause (setSavedValue).
#include <Geode/Geode.hpp>
#include <Geode/Modify.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <Geode/binding/GJBaseGameLayer.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <Geode/binding/GameObject.hpp>
#include <Geode/binding/PauseLayer.hpp>
#include <Geode/utils/cocos.hpp>
#include <Geode/cocos/draw_nodes/CCDrawNode.h>
#include <Geode/ui/Button.hpp>

#include <cmath>
#include <vector>

#include "raycast_bot.hpp"

using namespace geode::prelude;

// ------------------------------------------------------------------ //
// Trạng thái bot (persist qua setSavedValue)
// ------------------------------------------------------------------ //
static bool botEnabledVal()   { return Mod::get()->getSavedValue<bool>("bot_enabled", false); }
static bool showCurvesVal()   { return Mod::get()->getSavedValue<bool>("show_curves", true); }
static bool showHitboxesVal() { return Mod::get()->getSavedValue<bool>("show_hitboxes", true); }
static float waveCpsVal()     { return Mod::get()->getSavedValue<float>("wave_cps_limit", 8.0f); }
static void saveBoolVal(char const* k, bool v) { Mod::get()->setSavedValue(k, v); }

namespace {
bool isHazardId(int id) { return id == 1 || id == 2 || id == 3; }
bool isPortalId(int id) {
    return id == 12 || id == 13 || id == 14 || id == 15 ||
           id == 16 || id == 17 || id == 18 || id == 99;
}
bool isOrbId(int id) {
    // vàng/xanh dương/hồng/đỏ/đen/xanh lá (heuristic — calibrate trong GD)
    return id == 1022 || id == 1292 || id == 1331 || id == 1759 || id == 1904;
}
// Portal phụ thuộc: gravity / speed / size
bool isGravityPortalId(int id) { return id == 990; }
bool isMiniPortalId(int id)    { return id == 101 || id == 111; }
float speedMultOf(int id) {
    switch (id) {
        case 200: return 2.0f;   // 2x
        case 201: return 0.5f;   // 0.5x
        case 202: return 3.0f;   // 3x
        case 203: return 1.0f;   // 1x
        case 2853: return 0.75f; // ?
        default: return 1.0f;
    }
}
bool isSpeedPortalId(int id) { return id == 200 || id == 201 || id == 202 || id == 203; }

gd_logics::PlayerMode toMode(PlayerObject* p) {
    if (p->m_isDart) return gd_logics::PlayerMode::Wave;
    if (p->m_isShip) return gd_logics::PlayerMode::Ship;
    if (p->m_isBird) return gd_logics::PlayerMode::UFO;
    if (p->m_isBall) return gd_logics::PlayerMode::Ball;
    return gd_logics::PlayerMode::Cube;
}
}  // namespace

static CCDrawNode* s_debug = nullptr;

class $modify(PlayLayer) {
    struct Fields {
        bool m_held = false;
        float m_toggleTimer = 0.f;
        std::vector<gd_logics::Obstacle> m_obs;
        std::vector<gd_logics::Vec2> m_holdPts, m_relPts;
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
        st.is_upside_down = false;   // cập nhật từ player khi cần (calibrate)
        st.is_mini = false;
        st.radius = 6.f;
        st.lookahead = 500.f;

        // Đọc vật cản thật trong tầm nhìn.
        m_fields->m_obs.clear();
        if (this->m_objects) {
            for (GameObject* o : CCArrayExt<GameObject*>(this->m_objects)) {
                if (!o || o->m_isNoTouch || o->m_isDecoration || o->m_isDecoration2)
                    continue;
                auto r = o->getObjectRect();
                if (r.size.width <= 0.f || r.size.height <= 0.f) continue;
                if (r.getMaxX() < pos.x - 30.f || r.getMinX() > pos.x + 500.f)
                    continue;
                gd_logics::Obstacle ob;
                ob.box = {r.getMinX(), r.getMinY(), r.getMaxX(), r.getMaxY()};
                ob.type = gd_logics::ObstacleType::Solid;
                int id = o->m_objectID;
                if (isHazardId(id)) ob.type = gd_logics::ObstacleType::Hazard;
                else if (isPortalId(id)) {
                    ob.type = gd_logics::ObstacleType::Portal;
                    ob.is_gravity_portal = isGravityPortalId(id);
                    ob.speed_mult = speedMultOf(id);
                    ob.is_mini_portal = isMiniPortalId(id);
                } else if (isOrbId(id)) ob.type = gd_logics::ObstacleType::Orb;
                m_fields->m_obs.push_back(ob);
            }
        }

        // Mô phỏng 2 nhánh để vẽ + quyết định.
        auto ht = gd_logics::predictTrajectory(st, true, m_fields->m_obs);
        auto rt = gd_logics::predictTrajectory(st, false, m_fields->m_obs);
        m_fields->m_holdPts = ht.points;
        m_fields->m_relPts = rt.points;
        m_fields->m_holdHazard = ht.hit.hit && ht.hit.type == gd_logics::ObstacleType::Hazard;
        m_fields->m_relHazard = rt.hit.hit && rt.hit.type == gd_logics::ObstacleType::Hazard;

        if (!botEnabledVal()) return;

        bool desired = gd_logics::shouldHoldButton(st, m_fields->m_obs, m_fields->m_held);
        bool final = desired;
        if (st.mode == gd_logics::PlayerMode::Wave && desired != m_fields->m_held) {
            float minSec = gd_logics::cpsToMinToggleMs(waveCpsVal()) / 1000.f;
            m_fields->m_toggleTimer += dt ? dt : 1.f / 60.f;
            if (m_fields->m_toggleTimer < minSec) final = m_fields->m_held;
            else m_fields->m_toggleTimer = 0.f;
        }
        if (final && !m_fields->m_held) player->pushButton(PlayerButton::Jump);
        else if (!final && m_fields->m_held) player->releaseButton(PlayerButton::Jump);
        m_fields->m_held = final;
    }

    void draw() {
        PlayLayer::draw();
        if (!showCurvesVal() && !showHitboxesVal()) {
            if (s_debug) { s_debug->removeFromParent(); s_debug = nullptr; }
            return;
        }
        if (!s_debug) { s_debug = CCDrawNode::create(); this->addChild(s_debug, 80); }
        s_debug->clear();

        auto polyline = [this](std::vector<gd_logics::Vec2> const& pts, ccColor4F c) {
            for (std::size_t i = 0; i + 1 < pts.size(); ++i)
                s_debug->drawSegment({pts[i].x, pts[i].y}, {pts[i + 1].x, pts[i + 1].y}, 1.f, c);
        };
        if (showCurvesVal()) {
            polyline(m_fields->m_holdPts,
                     m_fields->m_holdHazard ? ccColor4F{1, 0, 0, 1} : ccColor4F{0, 1, 0, 1});
            ccColor4F rc = {0, 1, 0, 0.6f};
            if (m_fields->m_relHazard) rc = {1, 0, 0, 0.6f};
            polyline(m_fields->m_relPts, rc);
        }
        if (showHitboxesVal()) {
            auto box = [this](gd_logics::AABB const& b, ccColor4F c) {
                float x0 = b.xmin, x1 = b.xmax, y0 = b.ymin, y1 = b.ymax;
                s_debug->drawSegment({x0, y0}, {x1, y0}, 1.f, c);
                s_debug->drawSegment({x1, y0}, {x1, y1}, 1.f, c);
                s_debug->drawSegment({x1, y1}, {x0, y1}, 1.f, c);
                s_debug->drawSegment({x0, y1}, {x0, y0}, 1.f, c);
            };
            for (auto const& ob : m_fields->m_obs) {
                ccColor4F c = {1, 0, 0, 1};
                if (ob.type == gd_logics::ObstacleType::Orb ||
                    ob.type == gd_logics::ObstacleType::Portal)
                    c = {0, 0.5f, 1, 1};
                else if (ob.type == gd_logics::ObstacleType::Solid)
                    c = {0.6f, 0.6f, 0.6f, 1};
                box(ob.box, c);
            }
        }
    }
};

// ------------------------------------------------------------------ //
// PauseLayer: bật/tắt nhanh cho cảm ứng điện thoại
// ------------------------------------------------------------------ //
class $modify(PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();

        float w = CCDirector::get()->getWinSize().width;
        auto win = CCDirector::get()->getWinSize();
        float cx = w / 2.f, cy = win.height - 70.f;

                auto botBtn = geode::Button::createWithLabel(
            botEnabledVal() ? "Bot: ON" : "Bot: OFF", "bigFont.fnt",
            [](geode::Button*) { saveBoolVal("bot_enabled", !botEnabledVal()); });
        botBtn->setPosition({cx, cy + 40.f});
        this->addChild(botBtn);

        auto curveBtn = geode::Button::createWithLabel(
            showCurvesVal() ? "Curves: ON" : "Curves: OFF", "bigFont.fnt",
            [](geode::Button*) { saveBoolVal("show_curves", !showCurvesVal()); });
        curveBtn->setPosition({cx, cy + 10.f});
        this->addChild(curveBtn);

        auto hitBtn = geode::Button::createWithLabel(
            showHitboxesVal() ? "Hitboxes: ON" : "Hitboxes: OFF", "bigFont.fnt",
            [](geode::Button*) { saveBoolVal("show_hitboxes", !showHitboxesVal()); });
        hitBtn->setPosition({cx, cy - 20.f});
        this->addChild(hitBtn);

        auto cpsMinus = geode::Button::createWithLabel("CPS -", "bigFont.fnt",
            [](geode::Button*) {
                Mod::get()->setSavedValue("wave_cps_limit",
                    std::max(1.0f, waveCpsVal() - 1.0f));
            });
        cpsMinus->setPosition({cx - 60.f, cy - 60.f});
        this->addChild(cpsMinus);

        auto cpsPlus = geode::Button::createWithLabel("CPS +", "bigFont.fnt",
            [](geode::Button*) {
                Mod::get()->setSavedValue("wave_cps_limit",
                    std::min(20.0f, waveCpsVal() + 1.0f));
            });
        cpsPlus->setPosition({cx + 60.f, cy - 60.f});
        this->addChild(cpsPlus);
    }
};
