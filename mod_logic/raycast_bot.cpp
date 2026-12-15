// raycast_bot.cpp — cài đặt Slab AABB + quét 2 tia + quyết định giữ nút.

#include "raycast_bot.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace gd_logics {

std::optional<float> ray_aabb_intersect(const Vec2& origin, const Vec2& dir, const AABB& box) {
    const float kEps = 1e-6F;

    float tmin = 0.0F;
    float tmax = std::numeric_limits<float>::infinity();

    // Trục X
    if (std::abs(dir.x) < kEps) {
        if (origin.x < box.xmin || origin.x > box.xmax) {
            return std::nullopt;  // song song, nằm ngoài
        }
    } else {
        float t1 = (box.xmin - origin.x) / dir.x;
        float t2 = (box.xmax - origin.x) / dir.x;
        if (t1 > t2) std::swap(t1, t2);
        tmin = std::max(tmin, t1);
        tmax = std::min(tmax, t2);
    }

    // Trục Y
    if (std::abs(dir.y) < kEps) {
        if (origin.y < box.ymin || origin.y > box.ymax) {
            return std::nullopt;
        }
    } else {
        float t1 = (box.ymin - origin.y) / dir.y;
        float t2 = (box.ymax - origin.y) / dir.y;
        if (t1 > t2) std::swap(t1, t2);
        tmin = std::max(tmin, t1);
        tmax = std::min(tmax, t2);
    }

    if (tmax < 0.0F) return std::nullopt;       // box nằm hoàn toàn phía sau
    if (tmin > tmax) return std::nullopt;       // khe hở

    // Gốc tia bên trong box -> khoảng cách 0.
    if (tmin < 0.0F) tmin = 0.0F;
    return tmin;
}

namespace {
inline bool is_blocking(ObstacleType t) {
    return t == ObstacleType::Hazard || t == ObstacleType::Solid || t == ObstacleType::Portal;
}

// Quét một tia với hướng (cos, sin); trả về bản ghi chạm gần nhất.
ObstacleType scan_one_ray(
    const Vec2& pos,
    float dir_x,
    float dir_y,
    std::span<const Obstacle> obstacles,
    float lookahead,
    float& out_dist
) {
    out_dist = std::numeric_limits<float>::infinity();
    ObstacleType best = ObstacleType::None;

    const Vec2 dir{dir_x, dir_y};
    const float x_ahead = pos.x + lookahead;

    for (const Obstacle& ob : obstacles) {
        if (!is_blocking(ob.type)) continue;
        // Bỏ qua hitbox không nằm trong vùng nhìn [px, px + lookahead].
        if (ob.box.xmax < pos.x || ob.box.xmin > x_ahead) continue;

        if (auto t = ray_aabb_intersect(pos, dir, ob.box)) {
            if (*t < out_dist) {
                out_dist = *t;
                best = ob.type;
            }
        }
    }
    return best;
}
}  // namespace

RayScan scan_dual_rays(Vec2 pos, std::span<const Obstacle> obstacles, float lookahead) {
    RayScan scan;
    scan.type_up = scan_one_ray(pos, kHalfLady, kHalfLady, obstacles, lookahead, scan.dist_up);
    scan.type_down = scan_one_ray(pos, kHalfLady, -kHalfLady, obstacles, lookahead, scan.dist_down);
    if (scan.type_up == ObstacleType::None) scan.dist_up = std::numeric_limits<float>::infinity();
    if (scan.type_down == ObstacleType::None) scan.dist_down = std::numeric_limits<float>::infinity();
    return scan;
}

bool shouldHoldButton(
    BotMode mode,
    const RayScan& scan,
    bool held,
    float speed_mult,
    float min_safe_dist,
    float base_threshold
) {
    const float sp = std::clamp(speed_mult, 0.25F, 4.0F);
    const float danger = kDangerWindow * sp;

    switch (mode) {
        case BotMode::Wave: {
            // NGƯỠNG PHẢN XẠ THÍCH ỨNG theo độ rộng hành lang: tổng 2 tia co
            // ngưỡng sát lại khi khe hẹp -> 2 tia luân phiên giữ/nhả liên tục.
            float corridor = scan.dist_up + scan.dist_down;
            float thresh = std::clamp(
                corridor * kWaveAdaptiveFactor,
                min_safe_dist * sp,
                base_threshold * sp
            );
            const bool up = scan.type_up != ObstacleType::None && scan.dist_up <= thresh;
            const bool down = scan.type_down != ObstacleType::None && scan.dist_down <= thresh;
            if (down && !up) return true;     // cản dưới -> giữ (bay lên)
            if (up && !down) return false;    // cản trên -> nhả (hạ xuống)
            if (down && up) {
                // Kẹp cả 2: né về phía có khoảng trống lớn hơn; khi khe hẹp
                // ngưỡng co nhỏ nên dist dao động -> tự spam đảo chiều.
                return scan.dist_down < scan.dist_up;
            }
            return held;  // hành lang thoáng: giữ nguyên trạng thái
        }
        case BotMode::Ship: {
            const bool up_blocked = scan.type_up != ObstacleType::None && scan.dist_up <= danger;
            const bool down_blocked = scan.type_down != ObstacleType::None && scan.dist_down <= danger;
            if (down_blocked && !up_blocked) return true;    // cản dưới -> bay lên
            if (up_blocked && !down_blocked) return false;   // cản trên -> hạ xuống
            if (down_blocked && up_blocked) return scan.dist_down < scan.dist_up;
            return held;  // an toàn: giữ nguyên trạng thái
        }
        case BotMode::Cube: {
            const float jump_win = kCubeJumpWindow * sp;
            const float ceil_clear = kCubeCeilingClearance * sp;
            const bool spike_ahead =
                scan.type_down != ObstacleType::None && scan.dist_down <= jump_win;
            const bool ceiling_near =
                scan.type_up != ObstacleType::None && scan.dist_up <= ceil_clear;
            if (ceiling_near) return false;   // trần quá gần -> cấm nhảy
            if (spike_ahead) return true;     // gai ngay trước chân -> nhảy
            return false;
        }
    }
    return held;
}


static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

Trajectory predictTrajectory(
    PlayerState const& s, bool hold,
    std::span<const Obstacle> obstacles, int steps, float dt
) {
    float x = s.pos.x, y = s.pos.y, vy = s.vy;
    float r  = s.radius;
    float sp = clampf(s.speed, 0.5f, 4.0f);
    bool upside = s.is_upside_down;
    bool on_ground = s.is_on_ground;
    float g  = kGravityPerFrame2 * dt;

    Trajectory t;
    t.points.reserve(steps + 1);
    t.points.push_back({x, y});
    bool done = false;
    std::vector<bool> portalApplied(obstacles.size(), false);

    auto computeDX = [&]() { return sp * kBaseDxPerFrame * dt; };

    for (int i = 0; i < steps && x < s.pos.x + s.lookahead; ++i) {
        float prev_y = y;                       // y trước khi tích phân bước này
        float dx = computeDX();
        float gv = upside ? g : -g;            // gravity khớp hướng upside_down
        float thrust = upside ? -kShipThrust * dt : kShipThrust * dt;

        switch (s.mode) {
            case PlayerMode::Wave:
                x += dx;
                y += (hold ? 1.f : -1.f) * dx;
                vy = 0.f;
                break;
            case PlayerMode::Cube:
                x += dx;
                // Giữ nút LIÊN TỤC: mỗi khi chạm đất/nóc block trong lúc hold
                // thì bật xung nhảy mới (không giới hạn i==0).
                if (hold && on_ground) {
                    vy = upside ? -kJumpV : kJumpV;
                    on_ground = false;
                } else {
                    vy += gv;
                }
                y += vy * dt;
                break;
            case PlayerMode::Ship:
                x += dx;
                vy += gv + (hold ? thrust : 0.f);
                y += vy * dt;
                break;
            case PlayerMode::UFO:
                x += dx;
                vy += gv + (hold ? (upside ? -kUFOThrust * dt : kUFOThrust * dt) : 0.f);
                y += vy * dt;
                break;
            case PlayerMode::Ball: {
                x += dx;
                float dir = (hold ^ upside) ? g : -g;
                vy += dir;
                y += vy * dt;
                break;
            }
        }
        if (vy > kMaxRise) vy = kMaxRise;
        if (vy < -kMaxFall) vy = -kMaxFall;

        // Chặn mặt sàn (ground_y): không cho rơi xuyên; đứng sàn -> on_ground.
        if (!upside && y <= s.ground_y) {
            y = s.ground_y;
            vy = 0.f;
            on_ground = true;
        } else {
            on_ground = false;   // đang ở trên không
        }

        // Va chạm circle (x,y,r) vs từng obstacle; Portal/Orb KHÔNG chặn.
        for (std::size_t idx = 0; idx < obstacles.size(); ++idx) {
            auto const& o = obstacles[idx];
            if (o.type == ObstacleType::None) continue;
            if (o.box.xmax < x - r || o.box.xmin > x + r) continue;
            if (o.box.ymax < y - r || o.box.ymin > y + r) continue;
            float cx = clampf(x, o.box.xmin, o.box.xmax);
            float cy = clampf(y, o.box.ymin, o.box.ymax);
            float ddx = x - cx, ddy = y - cy;
            bool touched = (ddx * ddx + ddy * ddy) <= r * r;
            if (!touched) continue;

            if (o.type == ObstacleType::Portal) {
                // Xuyên portal: cập nhật vật lý CHỈ MỘT LẦN (tránh flip liên tục).
                if (!portalApplied[idx]) {
                    if (o.is_gravity_portal) upside = !upside;
                    if (o.speed_mult != 1.f) sp = clampf(sp * o.speed_mult, 0.5f, 4.0f);
                    if (o.is_mini_portal) r = 5.f;
                }
                portalApplied[idx] = true;
                continue;
            }
            if (o.type == ObstacleType::Orb) {
                if (!t.orb_touch.hit) {
                    PredictHit h;
                    h.hit = true; h.type = o.type; h.point = {cx, cy};
                    h.dist = x - s.pos.x;
                    t.orb_touch = h;
                }
                continue;
            }

            // Land lên NÓC SOLID (Cube/Ball/UFO) khi đang rơi từ trên xuống:
            // đặt ngay trên nóc rồi chạy tiếp (KHÔNG dừng đường).
            bool landOnSolid =
                (s.mode == PlayerMode::Cube || s.mode == PlayerMode::Ball ||
                 s.mode == PlayerMode::UFO) &&
                o.type == ObstacleType::Solid &&
                !upside && (prev_y - r >= o.box.ymax - 5.0f) && vy <= 0.f;
            if (landOnSolid) {
                y = o.box.ymax + r;
                vy = 0.f;
                on_ground = true;
                continue;
            }

            // Đâm cạnh bên / mặt dưới Solid hoặc Hazard -> DỪNG đường.
            if (!t.hit.hit) {
                PredictHit h;
                h.hit = true; h.type = o.type; h.point = {cx, cy};
                h.dist = x - s.pos.x;
                t.hit = h;
            }
            done = true;
            break;
        }
        t.points.push_back({x, y});
        if (done) break;
    }
    t.end_x = x; t.end_y = y;
    return t;
}

bool shouldHoldButton(
    PlayerState const& s, std::span<const Obstacle> obstacles,
    bool held, float min_safe_dist, float base_threshold
) {
    if (s.mode == PlayerMode::Wave) {
        // Vẫn dùng ngưỡng phản xạ thích ứng (spam qua khe hẹp).
        auto scan = scan_dual_rays(s.pos, obstacles, s.lookahead);
        float sp = clampf(s.speed, 0.25f, 4.0f);
        float corr = scan.dist_up + scan.dist_down;
        float thresh = clampf(corr * kWaveAdaptiveFactor,
                              min_safe_dist * sp, base_threshold * sp);
        bool up = scan.type_up != ObstacleType::None && scan.dist_up <= thresh;
        bool down = scan.type_down != ObstacleType::None && scan.dist_down <= thresh;
        if (down && !up) return true;
        if (up && !down) return false;
        if (down && up) return scan.dist_down < scan.dist_up;
        return held;
    }

    // 2 nhánh: Giữ vs Thả.
    auto ht = predictTrajectory(s, true, obstacles);
    auto rt = predictTrajectory(s, false, obstacles);

    auto score = [](Trajectory const& tr) -> float {
        if (!tr.hit.hit)
            return 1e9f + (tr.orb_touch.hit ? tr.orb_touch.dist : 0.f);
        if (tr.hit.type == ObstacleType::Hazard)
            return tr.hit.dist;                 // đâm hazard -> điểm thấp
        return tr.hit.dist + 5e5f;              // đâm solid -> vừa
    };

    // Orb: nếu nhánh THẢ rơi vào orb TRƯỚC hazard phía sau -> bấm giữ để đi qua.
    bool orbOverride = false;
    if (rt.orb_touch.hit) {
        float orbD = rt.orb_touch.dist;
        float blockD = rt.hit.hit ? rt.hit.dist : 1e9f;
        bool hazardAfter = rt.hit.hit &&
                           rt.hit.type == ObstacleType::Hazard && blockD > orbD;
        if (orbD < blockD && hazardAfter) orbOverride = true;
    }
    if (orbOverride) return true;

    float sHold = score(ht), sRel = score(rt);
    if (sHold > sRel) return true;
    if (sRel > sHold) return false;
    return held;
}
bool applyAntiJitter(bool current, bool desired, float& last_change_ms,
                     double now_ms, float min_change_ms) {
    if (desired != current) {
        if (now_ms - last_change_ms >= min_change_ms) {
            last_change_ms = static_cast<float>(now_ms);
            return desired;
        }
        return current;
    }
    return desired;
}

}  // namespace gd_logics