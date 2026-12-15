// main.cpp — GD Formula Bot (fixed: world-space CCDrawNode, real GameObjectType, clean PauseLayer)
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

#include <algorithm>
#include <cmath>
#include <vector>

#include "raycast_bot.hpp"

using namespace geode::prelude;

static bool botEnabledVal()   { return Mod::get()->getSavedValue<bool>("bot_enabled", false); }
static bool showCurvesVal()   { return Mod::get()->getSavedValue<bool>("show_curves", true); }
static bool showHitboxesVal() { return Mod::get()->getSavedValue<bool>("show_hitboxes", true); }
static float waveCpsVal()     { return Mod::get()->getSavedValue<float>("wave_cps_limit", 8.0f); }
static void saveBoolVal(char const* k, bool v) { Mod::get()->setSavedValue(k, v); }

namespace {
gd_logics::PlayerMode toMode(PlayerObject* p) {
    if (p->m_isDart) return gd_logics::PlayerMode::Wave;
    if (p->m_isShip) return gd_logics::PlayerMode::Ship;
    if (p->m_isBird) return gd_logics::PlayerMode::UFO;
    if (p->m_isBall) return gd_logics::PlayerMode::Ball;
    return gd_logics::PlayerMode::Cube;
}

bool classifyObject(GameObject* o, gd_logics::Obstacle& ob) {
    auto t = o->m_objectType;
    if (t == GameObjectType::Decoration) return false;

    if (t == GameObjectType::Hazard || t == GameObjectType::AnimatedHazard) {
        ob.type = gd_logics::ObstacleType::Hazard;
        return true;
    }
    // Orb / ring các loại (SDK v6.1.0: YellowJumpRing, PinkJumpRing, RedJumpRing,
    // GreenRing, DropRing, DashRing, GravityDashRing; không có BlueJumpRing).
    if (t == GameObjectType::YellowJumpRing || t == GameObjectType::PinkJumpRing ||
        t == GameObjectType::RedJumpRing    || t == GameObjectType::GreenRing ||
        t == GameObjectType::DropRing       || t == GameObjectType::DashRing ||
        t == GameObjectType::GravityDashRing) {
        ob.type = gd_logics::ObstacleType::Orb;
        return true;
    }
    if (t == GameObjectType::InverseGravityPortal || t == GameObjectType::NormalGravityPortal) {
        ob.type = gd_logics::ObstacleType::Portal;
        ob.is_gravity_portal = true;
        return true;
    }
    if (t == GameObjectType::MiniSizePortal || t == GameObjectType::RegularSizePortal) {
        ob.type = gd_logics::ObstacleType::Portal;
        ob.is_mini_portal = true;
        return true;
    }
    if (t == GameObjectType::CubePortal || t == GameObjectType::ShipPortal ||
        t == GameObjectType::BallPortal || t == GameObjectType::UfoPortal  ||
        t == GameObjectType::WavePortal) {
        ob.type = gd_logics::ObstacleType::Portal;
        return true;
    }
    if (t == GameObjectType::Solid || t == GameObjectType::Slope) {
        ob.type = gd_logics::ObstacleType::Solid;
        return true;
    }
    return false;
}
}  // namespace

class $modify(PlayLayer) {
    struct Fields {
        bool m_held = false;
        float m_toggleTimer = 0.f;
        CCDrawNode* m_debug = nullptr;
        std::vector<gd_logics::Obstacle> m_obs;
        std::vector<gd_logics::Vec2> m_holdPts, m_relPts;
        bool m_holdHazard = false, m_relHazard = false;
        bool m_holdStopped = false, m_relStopped = false;
        float m_groundY = 105.f;
        float m_radius = 6.f;
    };

    // Hook per-frame đáng tin trên android64 2.2091 (PlayLayer::update không
    // ổn định) — gọi base rồi làm mọi việc + vẽ ngay trong hàm này.
    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);

        auto* player = this->m_player1;
        if (!player) return;
        auto pos = player->getPosition();
        if (player->m_isOnGround && !player->m_isUpsideDown)
            m_fields->m_groundY = pos.y;

        gd_logics::PlayerState st;
        st.pos = {pos.x, pos.y};
        st.vy = static_cast<float>(player->m_yVelocity);
        st.mode = toMode(player);
        st.speed = static_cast<float>(player->m_playerSpeed);
        st.is_upside_down = player->m_isUpsideDown;
        st.is_on_ground = player->m_isOnGround;
        st.ground_y = m_fields->m_groundY;
        st.is_mini = (player->m_vehicleSize < 0.8f);
        st.radius = st.is_mini ? 4.f : 6.f;
        m_fields->m_radius = st.radius;
        st.lookahead = 500.f;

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
                if (!classifyObject(o, ob)) continue;
                m_fields->m_obs.push_back(ob);
            }
        }

        auto ht = gd_logics::predictTrajectory(st, true, m_fields->m_obs);
        auto rt = gd_logics::predictTrajectory(st, false, m_fields->m_obs);
        m_fields->m_holdPts = ht.points;
        m_fields->m_relPts = rt.points;
        m_fields->m_holdHazard = ht.hit.hit && ht.hit.type == gd_logics::ObstacleType::Hazard;
        m_fields->m_relHazard = rt.hit.hit && rt.hit.type == gd_logics::ObstacleType::Hazard;
        m_fields->m_holdStopped = ht.hit.hit;   // Hazard hoặc đâm cạnh Solid
        m_fields->m_relStopped = rt.hit.hit;

        this->renderDebug();

        if (!botEnabledVal()) return;

        bool desired = gd_logics::shouldHoldButton(st, m_fields->m_obs, m_fields->m_held);
        bool final = desired;
        if (st.mode == gd_logics::PlayerMode::Wave && desired != m_fields->m_held) {
            float minSec = gd_logics::cpsToMinToggleMs(waveCpsVal()) / 1000.f;
            m_fields->m_toggleTimer += dt > 0.f ? dt : (1.f / 60.f);
            if (m_fields->m_toggleTimer < minSec) final = m_fields->m_held;
            else m_fields->m_toggleTimer = 0.f;
        }
        if (final != m_fields->m_held) {
            if (final) player->pushButton(PlayerButton::Jump);
            else player->releaseButton(PlayerButton::Jump);
            m_fields->m_held = final;
        }
    }

    void onQuit() {
        PlayLayer::onQuit();
        m_fields->m_debug = nullptr;   // tránh con trỏ rác khi thoát màn chơi
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        m_fields->m_held = false;         // tránh kẹt trạng thái nút khi respawn
        m_fields->m_toggleTimer = 0.f;
    }

private:
    // Vẽ 2 đường cong + khung hitbox (world-space trên m_objectLayer).
    void renderDebug() {
        if (!this->m_objectLayer) return;

        if (!showCurvesVal() && !showHitboxesVal()) {
            if (m_fields->m_debug) m_fields->m_debug->clear();
            return;
        }
        if (!m_fields->m_debug) {
            m_fields->m_debug = CCDrawNode::create();
            this->m_objectLayer->addChild(m_fields->m_debug, 9999);
        }
        auto* dbg = m_fields->m_debug;
        dbg->clear();

        auto polyline = [dbg](std::vector<gd_logics::Vec2> const& pts, ccColor4F c) {
            for (std::size_t i = 0; i + 1 < pts.size(); ++i)
                dbg->drawSegment({pts[i].x, pts[i].y}, {pts[i + 1].x, pts[i + 1].y}, 1.1f, c);
        };
        if (showCurvesVal()) {
            // Hold: xanh lá đậm / đỏ khi chạm Hazard
            polyline(m_fields->m_holdPts,
                     m_fields->m_holdHazard ? ccColor4F{1, 0.2f, 0.2f, 1} : ccColor4F{0, 1, 0.25f, 1});
            // Release: xanh mờ / đỏ mờ
            polyline(m_fields->m_relPts,
                     m_fields->m_relHazard ? ccColor4F{1, 0.2f, 0.2f, 0.7f} : ccColor4F{0, 1, 0.25f, 0.55f});
        }
        // Hitbox nhân vật tại điểm dừng đường (giống Show Trajectory)
        auto hitSquare = [dbg](gd_logics::Vec2 c, float rr, ccColor4F col) {
            dbg->drawSegment({c.x - rr, c.y - rr}, {c.x + rr, c.y - rr}, 1.0f, col);
            dbg->drawSegment({c.x + rr, c.y - rr}, {c.x + rr, c.y + rr}, 1.0f, col);
            dbg->drawSegment({c.x + rr, c.y + rr}, {c.x - rr, c.y + rr}, 1.0f, col);
            dbg->drawSegment({c.x - rr, c.y + rr}, {c.x - rr, c.y - rr}, 1.0f, col);
        };
        if (showCurvesVal()) {
            if (m_fields->m_holdStopped && !m_fields->m_holdPts.empty())
                hitSquare(m_fields->m_holdPts.back(), m_fields->m_radius, {1, 0.2f, 0.2f, 1});
            if (m_fields->m_relStopped && !m_fields->m_relPts.empty())
                hitSquare(m_fields->m_relPts.back(), m_fields->m_radius, {1, 0.2f, 0.2f, 1});
        }
        if (showHitboxesVal()) {
            auto box = [dbg](gd_logics::AABB const& b, ccColor4F c) {
                dbg->drawSegment({b.xmin, b.ymin}, {b.xmax, b.ymin}, 1.0f, c);
                dbg->drawSegment({b.xmax, b.ymin}, {b.xmax, b.ymax}, 1.0f, c);
                dbg->drawSegment({b.xmax, b.ymax}, {b.xmin, b.ymax}, 1.0f, c);
                dbg->drawSegment({b.xmin, b.ymax}, {b.xmin, b.ymin}, 1.0f, c);
            };
            for (auto const& ob : m_fields->m_obs) {
                ccColor4F c = {0.6f, 0.6f, 0.6f, 1.f};
                if (ob.type == gd_logics::ObstacleType::Hazard) c = {1, 0, 0, 1};
                else if (ob.type == gd_logics::ObstacleType::Orb ||
                         ob.type == gd_logics::ObstacleType::Portal) c = {0, 0.6f, 1, 1};
                box(ob.box, c);
            }
        }
    }
};

class $modify(PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();

        float lx = 78.f;

        // Tạo button + lấy label BM và cập nhật ON/OFF ngay khi bấm
        auto makeBtn = [lx](std::string base, std::string key, bool cur, float y) {
            auto lbl = CCLabelBMFont::create((cur ? base + ": ON" : base + ": OFF").c_str(), "bigFont.fnt");
            auto* btn = geode::Button::createWithNode(
                lbl,
                [key, base, lbl](geode::Button*) {
                    bool next = !Mod::get()->getSavedValue<bool>(key, false);
                    Mod::get()->setSavedValue(key, next);
                    lbl->setString((next ? base + ": ON" : base + ": OFF").c_str());
                });
            btn->setScale(0.45f);
            btn->setPosition({lx, y});
            return btn;
        };

        auto* botBtn = makeBtn("Bot", "bot_enabled", botEnabledVal(), 150.f);
        this->addChild(botBtn, 100);
        auto* curveBtn = makeBtn("Curves", "show_curves", showCurvesVal(), 125.f);
        this->addChild(curveBtn, 100);
        auto* hitBtn = makeBtn("Hitbox", "show_hitboxes", showHitboxesVal(), 100.f);
        this->addChild(hitBtn, 100);

        auto* cpsLbl = CCLabelBMFont::create(
            fmt::format("CPS: {}", static_cast<int>(waveCpsVal())).c_str(), "bigFont.fnt");
        cpsLbl->setScale(0.42f);
        cpsLbl->setPosition({lx, 75.f});
        this->addChild(cpsLbl, 100);

        auto* cpsMinus = geode::Button::createWithLabel("-", "bigFont.fnt",
            [cpsLbl](geode::Button*) {
                float v = std::max(1.0f, waveCpsVal() - 1.0f);
                Mod::get()->setSavedValue("wave_cps_limit", v);
                cpsLbl->setString(fmt::format("CPS: {}", static_cast<int>(v)).c_str());
            });
        cpsMinus->setScale(0.45f);
        cpsMinus->setPosition({lx - 38.f, 75.f});
        this->addChild(cpsMinus, 100);

        auto* cpsPlus = geode::Button::createWithLabel("+", "bigFont.fnt",
            [cpsLbl](geode::Button*) {
                float v = std::min(20.0f, waveCpsVal() + 1.0f);
                Mod::get()->setSavedValue("wave_cps_limit", v);
                cpsLbl->setString(fmt::format("CPS: {}", static_cast<int>(v)).c_str());
            });
        cpsPlus->setScale(0.45f);
        cpsPlus->setPosition({lx + 38.f, 75.f});
        this->addChild(cpsPlus, 100);
    }
};
