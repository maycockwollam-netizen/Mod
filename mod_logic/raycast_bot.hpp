// raycast_bot.hpp — Bot tự chơi bằng cảm biến 2 tia (thuần C++20, KHÔNG UI).
//
// Chiến lược:
//   * Từ vị trí nhân vật (px, py) bắn 2 tia VỀ PHÍA TRƯỚC (cùng hướng +x):
//       - tia trên: +45 độ
//       - tia dưới: -45 độ
//   * Chỉ quét các hitbox vật cản có x trong [px, px + lookahead].
//   * Mỗi tia trả về khoảng cách + loại vật cản đầu tiên chạm:
//       Hazard / Solid / Portal / None.
//   * shouldHoldButton(mode, scan, held) quyết định giữ hay nhả nút.
//
// Toàn bộ là toán học 2D thuần (Slab AABB) — không phụ thuộc Geode/Cocos,
// nên test được độc lập.

#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace gd_logics {

enum class ObstacleType : std::uint8_t {
    None = 0,
    Hazard = 1,   // gai / vật cản chết người
    Solid = 2,    // khối chặn
    Portal = 3,   // cổng đổi chế độ
};

enum class BotMode : std::uint8_t {
    Cube = 0,
    Ship = 1,
    Wave = 2,
};

struct Vec2 {
    float x = 0.0F;
    float y = 0.0F;

    friend bool operator==(const Vec2&, const Vec2&) = default;
};

struct AABB {
    float xmin = 0.0F;
    float ymin = 0.0F;
    float xmax = 0.0F;
    float ymax = 0.0F;

    float center_x() const { return (xmin + xmax) * 0.5F; }
    float center_y() const { return (ymin + ymax) * 0.5F; }
    float width() const { return xmax - xmin; }
    float height() const { return ymax - ymin; }
};

struct Obstacle {
    AABB box;
    ObstacleType type = ObstacleType::None;
};

// Kết quả một tia: t (tham số dọc tia) của lần chạm gần nhất.
struct RayHit {
    bool hit = false;
    float t = 0.0F;
};

// --------------------------------------------------------------------------- //
// Slab AABB (xen 2 phép chiếu trực giao theo trục)
// --------------------------------------------------------------------------- //

// Tia: origin = o, direction = d (KHÔNG cần chuẩn hoá trước). Trả về t>=0 gần
// nhất tại đó tia đi vào AABB, hoặc std::nullopt nếu không chạm. Chuẩn theo:
//   tia = o + t*d, t >= 0
// Trả về t = entry distance; nếu gốc nằm TRONG box trả về 0.
std::optional<float> ray_aabb_intersect(const Vec2& origin, const Vec2& dir, const AABB& box);

// --------------------------------------------------------------------------- //
// Quét 2 tia ±45°
// --------------------------------------------------------------------------- //

struct RayScan {
    // Khoảng cách DỌC TIA đến vật cản đầu tiên (vô cùng khi trong tầm nhìn
    // không có vật cản). Quy ước: vô cùng thì type = None.
    float dist_up = std::numeric_limits<float>::infinity();
    ObstacleType type_up = ObstacleType::None;
    float dist_down = std::numeric_limits<float>::infinity();
    ObstacleType type_down = ObstacleType::None;
};

// Quét tất cả vật cản trong [px, px + lookahead]. Mỗi tia lấy VẬT CẢN GẦN
// NHẤT. Chỉ đếm vật cản "chạm được" (Hazard/Solid/Portal) — vật cản None
// (deco) không ảnh hưởng quyết định.
RayScan scan_dual_rays(Vec2 pos, std::span<const Obstacle> obstacles, float lookahead);

// --------------------------------------------------------------------------- //
// Ra quyết định (Wave / Ship / Cube)
// --------------------------------------------------------------------------- //

// Hằng số an toàn (đơn vị GD, tinh chỉnh khi calibrate trong editor).
inline constexpr float kPiOver4 = 0.7853981633974483F;           // 45°
inline constexpr float kHalfLady = 0.7071067811865476F;          // cos45 = sin45
inline constexpr float kLookaheadDefault = 400.0F;
// Khoảng cách tối đa để coi vật cản là "nguy hiểm cần né" (đổi theo tốc độ).
inline constexpr float kDangerWindow = 260.0F;
// Cube: khoảng cách dọc (-45° tia dưới) để quyết định nhảy.
inline constexpr float kCubeJumpWindow = 200.0F;
// Cube: trần/vật cản trên gần dưới ngưỡng này -> CẤM nhảy (tránh đập đầu).
inline constexpr float kCubeCeilingClearance = 90.0F;
// Wave: hệ số co ngưỡng theo độ rộng hành lang (tổng 2 tia). Khe càng hẹp
// ngưỡng càng co sát -> 2 tia spam push/release luân phiên, không bị kẹt.
inline constexpr float kWaveAdaptiveFactor = 0.35F;

// must_hold -> hành vi giữ nút ở chế độ hiện tại.
//
// Wave/Ship (giữ nút = bay LÊN):
//   * cản dưới (tia -45 chạm) gần hơn -> giữ để vọt lên
//   * cản trên (tia +45 chạm) gần hơn -> nhả để hạ xuống
//   * cả hai bị chặn -> né về phía có không gian rộng hơn
//   * cả hai trống -> giữ nguyên trạng thái đang giữ (duy trì cao độ)
//
// Wave thêm NGƯỠNG PHẢN XẠ THÍCH ỨNG: ngưỡng co theo độ rộng hành lang
// (``threshold = clamp((dist_up+dist_down)*0.35, min_safe_dist, base_threshold)``)
// nên khi gặp khe hẹp phải spam, 2 tia luân phiên pushButton/releaseButton
// liên tục mà không bị kẹt khi cả 2 tia cùng gần tường.
//
// Cube (giữ nút = nhảy):
//   * tia dưới chạm hazard trong cửa sổ nhảy -> giữ (nhảy)
//   * tia trên chạm (trần) -> nhả (đừng nhảy vào trần)
//   * còn lại -> nhả
bool shouldHoldButton(
    BotMode mode,
    const RayScan& scan,
    bool held,
    float speed_mult = 1.0F,
    float min_safe_dist = 30.0F,   // Wave: ngưỡng tối thiểu để không spam loạn
    float base_threshold = 220.0F  // Wave: ngưỡng nền (rộng rãi) khi hành lang thoáng
);

}  // namespace gd_logics