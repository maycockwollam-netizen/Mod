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

}  // namespace gd_logics