// test_raycast.cpp — kiểm tra độ chính xác thuật toán Slab AABB + quét 2 tia.
// Biên dịch & chạy độc lập (không cần Geode):
//   g++ -std=c++20 -O2 test_raycast.cpp ../raycast_bot.cpp -o raycast_tests
//   ./raycast_tests

#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

#include "../raycast_bot.hpp"

using namespace gd_logics;

namespace {

int g_failures = 0;
int g_checks = 0;

void check(bool cond, const char* msg) {
    ++g_checks;
    if (!cond) {
        ++g_failures;
        std::printf("  [FAIL] %s\n", msg);
    }
}

void check_close(float got, float want, float tol, const char* msg) {
    ++g_checks;
    if (std::abs(got - want) > tol) {
        ++g_failures;
        std::printf("  [FAIL] %s: got=%g want=%g\n", msg, got, want);
    }
}

Obstacle make_obs(float cx, float cy, float w, float h, ObstacleType t) {
    AABB box{cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2};
    return {box, t};
}

}  // namespace

// ------------------------------------------------------------------------- //
// Slab AABB — accuracy
// ------------------------------------------------------------------------- //
void test_slab_basic() {
    std::printf("--- Slab AABB basic ---\n");
    // Tia ngang y=0 trúng box (10,-5)-(20,5) tại x=10 -> t=10
    auto hit = ray_aabb_intersect({0, 0}, {1, 0}, AABB{10, -5, 20, 5});
    check(hit.has_value(), "tia ngang phải trúng");
    if (hit) check_close(*hit, 10.0F, 1e-4F, "t ngang entry");

    // Tia ngang không trúng box bên trên
    auto miss = ray_aabb_intersect({0, 0}, {1, 0}, AABB{10, 10, 20, 20});
    check(!miss.has_value(), "tia ngang phải trượt box trên");

    // Điểm bắt đầu BÊN TRONG box -> t=0
    auto inside = ray_aabb_intersect({12, -2}, {1, 0}, AABB{10, -5, 20, 5});
    check(inside.has_value(), "gốc trong box phải hit");
    if (inside) check_close(*inside, 0.0F, 1e-5F, "gốc trong box t=0");

    // Box nằm phía SAU (âm x) -> không hit (tmax<0)
    auto behind = ray_aabb_intersect({0, 0}, {1, 0}, AABB{-20, -5, -10, 5});
    check(!behind.has_value(), "box sau lưng không hit");

    // Tia thẳng ĐỨNG dir=(0,1)
    auto vert = ray_aabb_intersect({5, 0}, {0, 1}, AABB{0, 10, 10, 20});
    check(vert.has_value(), "tia đứng phải trúng");
    if (vert) check_close(*vert, 10.0F, 1e-4F, "t đứng entry");
}

void test_slab_45deg() {
    std::printf("--- Slab AABB 45 deg ---\n");
    // Tia 45° từ (0,0) vào đúng góc box (20,20)-(30,30) -> t = 20 / cos45
    float d = std::sqrt(2.0F) / 2.0F;
    auto hit = ray_aabb_intersect({0, 0}, {d, d}, AABB{20, 20, 30, 30});
    check(hit.has_value(), "tia 45 phải trúng góc");
    if (hit) check_close(*hit, 20.0F / d, 1e-3F, "t 45 entry cornet");

    // Tia 45° vượt qua (bên dưới) box (20,40)-(30,50): không chạm
    auto miss = ray_aabb_intersect({0, 0}, {d, d}, AABB{20, 40, 30, 50});
    check(!miss.has_value(), "tia 45 trượt box cao");

    // Tia -45° (0.7071,-0.7071) từ (0,0) trúng box (35,-36)-(65,-24)
    auto down = ray_aabb_intersect({0, 0}, {d, -d}, AABB{35, -36, 65, -24});
    check(down.has_value(), "tia -45 phải trúng");
    if (down) check_close(*down, 35.0F / d, 1e-3F, "t -45 entry");
}

// ------------------------------------------------------------------------- //
// scan_dual_rays — 2 tia ±45
// ------------------------------------------------------------------------- //
void test_scan_two_rays() {
    std::printf("--- scan_dual_rays ---\n");
    std::vector<Obstacle> obs;
    // Vật cản dưới (hazard) tại (50,-30) và trên (solid) tại (50,40)
    obs.push_back(make_obs(50, -30, 30, 12, ObstacleType::Hazard));
    obs.push_back(make_obs(50, 40, 30, 30, ObstacleType::Solid));

    RayScan scan = scan_dual_rays({0, 0}, obs, 100.0F);
    check(scan.type_down == ObstacleType::Hazard, "tia dưới nhận hazard");
    check(scan.type_up == ObstacleType::Solid, "tia trên nhận solid");
    check(std::isfinite(scan.dist_down), "dist_down hữu hạn");
    check(std::isfinite(scan.dist_up), "dist_up hữu hạn");

    // Khoảng cách dọc -45° tới hazard ở dưới: entry x=35, t = 35 / cos45 ≈ 49.5
    float d = std::sqrt(2.0F) / 2.0F;
    check_close(scan.dist_down, 35.0F / d, 1e-2F, "dist_down entry theo công thức");
}

void test_scan_nearest_obstacle() {
    std::printf("--- scan_dual_rays nearest ---\n");
    // Hai hazard trên cùng tia dưới: cái gần (30,-28) và cái xa (90,-30)
    std::vector<Obstacle> obs;
    obs.push_back(make_obs(90, -30, 30, 12, ObstacleType::Hazard));
    obs.push_back(make_obs(30, -28, 30, 12, ObstacleType::Hazard));
    RayScan scan = scan_dual_rays({0, 0}, obs, 200.0F);
    check(scan.type_down == ObstacleType::Hazard, "tia dưới trúng hazard");
    // Cái gần (15,-34)-(45,-22): entry từ đáy box, t = 22/d ≈ 31.1
    // (cái xa (75,-36)-(105,-24) nằm dưới tia -45 nên không chạm).
    float d = std::sqrt(2.0F) / 2.0F;
    check_close(scan.dist_down, 22.0F / d, 1e-2F, "dist_down = entry đáy cận");
}

void test_scan_lookahead_filter() {
    std::printf("--- scan lookahead filter ---\n");
    // Vật cản vượt quá lookahead phải bị bỏ qua (type None, dist inf)
    std::vector<Obstacle> obs;
    obs.push_back(make_obs(80, -30, 30, 12, ObstacleType::Hazard));
    RayScan scan = scan_dual_rays({0, 0}, obs, 50.0F);
    check(scan.type_down == ObstacleType::None, "ngoài tầm nhìn -> None");
    check(std::isinf(scan.dist_down), "dist_down vô cùng khi ngoài tầm");
}

void test_scan_no_obstacles() {
    std::printf("--- scan no obstacles ---\n");
    RayScan scan = scan_dual_rays({0, 0}, {}, 100.0F);
    check(scan.type_up == ObstacleType::None && scan.type_down == ObstacleType::None,
          "không vật cản -> None");
}

// ------------------------------------------------------------------------- //
// shouldHoldButton
// ------------------------------------------------------------------------- //
void test_hold_wave_ship() {
    std::printf("--- shouldHoldButton wave/ship ---\n");

    RayScan down_only;
    down_only.type_down = ObstacleType::Hazard; down_only.dist_down = 50.0F;
    check(shouldHoldButton(BotMode::Wave, down_only, false), "cản dưới -> giữ lên");
    check(shouldHoldButton(BotMode::Ship, down_only, false), "ship cản dưới -> giữ");

    RayScan up_only;
    up_only.type_up = ObstacleType::Solid; up_only.dist_up = 40.0F;
    check(!shouldHoldButton(BotMode::Wave, up_only, true), "cản trên -> nhả");
    check(!shouldHoldButton(BotMode::Ship, up_only, true), "ship cản trên -> nhả");

    RayScan both;
    both.type_up = ObstacleType::Solid;  both.dist_up = 80.0F;
    both.type_down = ObstacleType::Hazard; both.dist_down = 30.0F;
    check(shouldHoldButton(BotMode::Wave, both, false),
          "cản dưới gần hơn -> lên (true)");

    RayScan both_rev;
    both_rev.type_up = ObstacleType::Hazard; both_rev.dist_up = 30.0F;
    both_rev.type_down = ObstacleType::Solid; both_rev.dist_down = 90.0F;
    check(!shouldHoldButton(BotMode::Wave, both_rev, true),
          "cản trên gần hơn -> nhả (false)");

    RayScan clear;
    check(!shouldHoldButton(BotMode::Wave, clear, false), "trống + đang nhả -> nhả");
    check(shouldHoldButton(BotMode::Ship, clear, true), "trống + đang giữ -> giữ");
}

void test_wave_narrow_corridor_spam() {
    std::printf("--- wave narrow corridor spam ---\n");
    // Khe Wave hẹp: 2 tia đều gần tường trên/dưới, khoảng cách dao động nhanh
    // quanh ngưỡng thích ứng -> bot phải spam giữ/nhả LUÂN PHIÊN qua khe.
    int changes = 0;
    bool held = false;
    bool saw_hold = false, saw_release = false;
    for (int i = 0; i < 60; ++i) {
        float ph = (float)i * 0.6f;
        float up = 30.f + 12.f * std::sin(ph);
        float dn = 30.f + 12.f * std::cos(ph);
        RayScan s;
        s.type_up = ObstacleType::Hazard;   s.dist_up = up;
        s.type_down = ObstacleType::Hazard; s.dist_down = dn;
        bool hold = shouldHoldButton(BotMode::Wave, s, held, 1.0f, 25.f, 120.f);
        if (hold != held) ++changes;
        if (hold) saw_hold = true; else saw_release = true;
        held = hold;
    }
    check(changes >= 10, "Wave khe hẹp: tia phải spam giữ/nhả liên tục qua khe");
    check(saw_hold && saw_release,
          "Wave khe hẹp: có cả lúc giữ lẫn lúc nhả (không kẹt 1 trạng thái)");

    // Hành lang RỘNG (cả 2 tia xa): không được spam loạn -> giữ trạng thái.
    int steady_changes = 0;
    bool steady = false;
    for (int i = 0; i < 20; ++i) {
        RayScan s;
        s.type_up = ObstacleType::Hazard;   s.dist_up = 400.f;
        s.type_down = ObstacleType::Hazard; s.dist_down = 410.f;
        bool hold = shouldHoldButton(BotMode::Wave, s, steady, 1.0f, 25.f, 120.f);
        if (hold != steady) ++steady_changes;
        steady = hold;
    }
    check(steady_changes == 0, "Wave hành lang thoáng: giữ nguyên trạng thái");
}



void test_gravity_portal_flips() {
    std::printf("--- gravity portal flips trajectory ---\n");
    PlayerState ps;
    ps.pos = {0.f, 0.f};
    ps.mode = PlayerMode::Cube;
    ps.vy = 0.f;
    ps.speed = 1.f;
    ps.radius = 6.f;
    Obstacle g;
    g.type = ObstacleType::Portal;
    g.is_gravity_portal = true;
    g.box = {4.f, -400.f, 10.f, 400.f};
    std::vector<Obstacle> obs = {g};

    Trajectory tr = predictTrajectory(ps, false, obs, 60, 1.0f);
    // Sau Gravity Portal trọng lực đảo -> cube rơi xuống rồi BAY LÊN.
    check(tr.end_y > tr.points[0].y,
          "Gravity Portal: đường cong đổi hướng (sau portal đi lên)");
    check(tr.points.size() > 2, "predictTrack qua portal vẫn chạy tiếp (không chặn)");
}

void test_anti_jitter() {
    std::printf("--- wave anti-jitter min_toggle_ms ---\n");
    float last_change_ms = -1e9f;   // bật toggle đầu tiên là hợp lệ
    bool cur = false;
    bool a = applyAntiJitter(cur, true, last_change_ms, 0.0, 40.0);
    check(a == true, "toggle đầu tiên được phép (bật)");
    bool b = applyAntiJitter(a, false, last_change_ms, 10.0, 40.0);
    check(b == true, "trong cửa sổ 40ms -> giữ nguyên (chống rung)");
    bool c = applyAntiJitter(b, false, last_change_ms, 50.0, 40.0);
    check(c == false, "sau 40ms -> cho phép đổi (tắt)");
    check(last_change_ms == 50.0f, "last_change_ms được cập nhật đúng");
    check(cpsToMinToggleMs(8.f) == 125.f, "cpsToMinToggleMs(8)=125ms");
}

void test_ground_clamp_flat_release() {
    std::printf("--- ground clamp: release flat ---\n");
    PlayerState ps;
    ps.pos = {0.f, 105.f}; ps.mode = PlayerMode::Cube; ps.vy = 0.f;
    ps.is_on_ground = true; ps.ground_y = 105.f;
    ps.radius = 6.f; ps.speed = 1.f; ps.lookahead = 500.f;
    Trajectory rel = predictTrajectory(ps, false, {}, 20);
    bool flat = true;
    for (auto const& q : rel.points)
        if (std::fabs(q.y - 105.f) > 0.6f) flat = false;
    check(flat, "Thả: chạy thẳng ngang trên ground_y (không chúi xuống đất)");
    check(rel.end_x > 50.f, "Thả: vẫn tiến về phía trước");
}

void test_predict_cube_hold_jump() {
    std::printf("--- cube hold jump (new physics) ---\n");
    PlayerState ps;
    ps.pos = {0.f, 105.f}; ps.mode = PlayerMode::Cube; ps.vy = 0.f;
    ps.is_on_ground = true; ps.ground_y = 105.f;
    ps.radius = 6.f; ps.speed = 1.f; ps.lookahead = 500.f;
    Trajectory ht = predictTrajectory(ps, true, {}, 40);
    float maxY = ht.points[0].y;
    for (auto const& q : ht.points) maxY = std::max(maxY, q.y);
    check(maxY > 105.f + 20.f, "Giữ: nhảy lên đủ cao trên sàn");
    bool landed = false;
    for (auto const& q : ht.points)
        if (std::fabs(q.y - 105.f) < 1.f) { landed = true; break; }
    check(landed, "Giữ: có lúc chạm lại mặt sàn (bunny-hop / ground clamp)");
}

void test_release_hits_spike_jump_clears() {
    std::printf("--- release flat hits spike, hold jumps over ---\n");
    PlayerState ps;
    ps.pos = {0.f, 105.f}; ps.mode = PlayerMode::Cube; ps.vy = 0.f;
    ps.is_on_ground = true; ps.ground_y = 105.f;
    ps.radius = 6.f; ps.speed = 1.f; ps.lookahead = 500.f;
    Obstacle spike;
    spike.type = ObstacleType::Hazard;
    spike.box = {40.f, 96.f, 70.f, 105.f};   // gai ngay trên sàn
    std::vector<Obstacle> obs = {spike};

    Trajectory rel = predictTrajectory(ps, false, obs, 60);
    check(rel.hit.hit && rel.hit.type == ObstacleType::Hazard,
          "Thả chạy trên sàn gặp gai -> Hazard");

    Trajectory hold = predictTrajectory(ps, true, obs, 60);
    bool clear = !(hold.hit.hit && hold.hit.type == ObstacleType::Hazard);
    check(clear, "Giữ: nhảy qua gai (không đâm Hazard)");

    bool jump = shouldHoldButton(ps, obs, false);
    check(jump, "Gai phía trước trên sàn -> nên bấm giữ (nhảy)");
}

void test_orb_override_hold() {
    std::printf("--- orb before hazard on ground ---\n");
    PlayerState ps;
    ps.pos = {0.f, 105.f}; ps.mode = PlayerMode::Cube; ps.vy = 0.f;
    ps.is_on_ground = true; ps.ground_y = 105.f;
    ps.radius = 6.f; ps.speed = 1.f; ps.lookahead = 500.f;
    std::vector<Obstacle> obs;
    obs.push_back({AABB{12.f, 0.f, 22.f, 300.f}, ObstacleType::Orb});
    obs.push_back({AABB{34.f, 0.f, 46.f, 300.f}, ObstacleType::Hazard});
    bool hold = shouldHoldButton(ps, obs, false);
    check(hold, "Orb trước Hazard trên sàn -> bấm giữ đúng lúc");
}

void test_advanced_wave_clear() {
    printf("--- shouldHoldButton advanced wave clear ---\n");
    PlayerState ps;
    ps.pos = {0.f, 0.f}; ps.mode = PlayerMode::Wave; ps.speed = 1.f;
    bool h = shouldHoldButton(ps, {}, false);
    check(h == false, "Wave trống: giữ trạng thái (không nhồi)");
}

void test_hold_cube() {
    std::printf("--- shouldHoldButton cube ---\n");

    RayScan ground_spike;
    ground_spike.type_down = ObstacleType::Hazard; ground_spike.dist_down = 60.0F;
    check(shouldHoldButton(BotMode::Cube, ground_spike, false), "gai phía trước -> nhảy");

    RayScan far_spike;
    far_spike.type_down = ObstacleType::Hazard; far_spike.dist_down = 1000.0F;
    check(!shouldHoldButton(BotMode::Cube, far_spike, false), "gai xa quá -> không nhảy");

    RayScan ceiling;
    ceiling.type_up = ObstacleType::Solid; ceiling.dist_up = 30.0F;
    ceiling.type_down = ObstacleType::Hazard; ceiling.dist_down = 50.0F;
    check(!shouldHoldButton(BotMode::Cube, ceiling, false), "trần gần -> đừng nhảy");

    RayScan clear;
    check(!shouldHoldButton(BotMode::Cube, clear, true), "không gì -> nhả");
}

int main() {
    test_slab_basic();
    test_slab_45deg();
    test_scan_two_rays();
    test_scan_nearest_obstacle();
    test_scan_lookahead_filter();
    test_scan_no_obstacles();
    test_hold_wave_ship();
    test_hold_cube();
    test_wave_narrow_corridor_spam();
    test_gravity_portal_flips();
    test_anti_jitter();
    test_ground_clamp_flat_release();
    test_predict_cube_hold_jump();
    test_release_hits_spike_jump_clears();
    test_orb_override_hold();
    test_advanced_wave_clear();

    std::printf("\n=== %d checks, %d failures ===\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}