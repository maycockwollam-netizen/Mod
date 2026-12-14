// test_spawner.cpp — kiểm tra chuyển JSON {objects, triggers} -> chuỗi GD.
// Biên dịch & chạy độc lập:
//   g++ -std=c++20 -O2 test_spawner.cpp ../spawner.cpp ../raycast_bot.cpp -o spawner_tests
//   ./spawner_tests

#include <cstdio>
#include <string>
#include <vector>

#include "../json.hpp"
#include "../spawner.hpp"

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
void check_eq(const std::string& got, const std::string& want, const char* msg) {
    ++g_checks;
    if (got != want) {
        ++g_failures;
        std::printf("  [FAIL] %s\n    got : %s\n    want: %s\n", msg, got.c_str(), want.c_str());
    }
}

}  // namespace

void test_from_json_ok() {
    std::printf("--- from_json ok ---\n");
    const char* json = R"({
        "objects": [
            {"id": 8, "x": 0, "y": 0, "rot": 0, "z_layer": 10, "z_order": 2,
             "color_role": "fill", "color_channel": 102, "opacity": 0.9,
             "group": 1, "collision": "solid"},
            {"id": 1, "x": 120.5, "y": -9, "rot": 0, "z_layer": 4, "z_order": 5,
             "color_role": "hazard", "color_channel": 103, "opacity": 1.0,
             "group": 2, "collision": "hazard"}
        ],
        "triggers": [
            {"type": "move", "x": 60, "y": 0, "target_group": 2,
             "params": {"move_y": -20, "duration": 1.0}}
        ]
    })";

    SpawnLevel level = SpawnLevel::from_json(gd_json::Value::parse(json));
    check(level.objects.size() == 2, "2 object");
    check(level.triggers.size() == 1, "1 trigger");
    const GdObject& o = level.objects[1];
    check(o.id == 1 && o.x == 120.5F && o.y == -9.0F, "object hazard parse đúng");
    check(o.group && *o.group == 2, "group parse đúng");
    check(o.collision == "hazard", "collision parse đúng");
    const GdTrigger& t = level.triggers[0];
    check(t.type == "move" && t.target_group == 2, "trigger parse đúng");
}

void test_gd_string() {
    std::printf("--- to_gd_string ---\n");
    const char* json = R"({
        "objects": [
            {"id": 8, "x": 10, "y": 20, "rot": 0, "z_layer": 10, "z_order": 0,
             "color_role": "fill", "color_channel": 102, "opacity": 1.0,
             "group": 3, "collision": "solid"}
        ],
        "triggers": [
            {"type": "pulse", "x": 0, "y": 0, "target_group": 3,
             "params": {"duration": 0.5}}
        ]
    })";
    SpawnLevel level = SpawnLevel::from_json(gd_json::Value::parse(json));
    // Object: id,1,x,2,y,6,rot,24,zlayer,25,zorder,21,colour,57,group
    check_eq(level.to_gd_string(),
             "8,1,10,2,20,6,0,24,10,25,0,21,102,57,3;1006,1,0,2,0,57,3,28,0.5",
             "chuỗi GD phẳng");
}

void test_spawn_commands() {
    std::printf("--- to_spawn_commands ---\n");
    const char* json = R"({
        "objects": [
            {"id": 1, "x": 30, "y": -3, "rot": 0, "z_layer": 4, "z_order": 1,
             "color_role": "hazard", "color_channel": 103, "opacity": 1.0,
             "collision": "hazard"}
        ],
        "triggers": []
    })";
    SpawnLevel level = SpawnLevel::from_json(gd_json::Value::parse(json));
    auto cmds = level.to_spawn_commands();
    check(cmds.size() == 1, "1 lệnh spawn object");
    check(cmds[0].find("id=1") != std::string::npos, "lệnh chứa id");
    check(cmds[0].find("collision=hazard") != std::string::npos, "lệnh chứa collision");
}

void test_obstacles_for_bot() {
    std::printf("--- to_obstacles ---\n");
    const char* json = R"({
        "objects": [
            {"id": 8, "x": 30, "y": 0, "rot": 0, "z_layer": 10, "z_order": 0,
             "color_role": "fill", "color_channel": 102, "opacity": 1.0,
             "collision": "solid"},
            {"id": 1, "x": 90, "y": -6, "rot": 0, "z_layer": 4, "z_order": 1,
             "color_role": "hazard", "color_channel": 103, "opacity": 1.0,
             "collision": "hazard"},
            {"id": 8, "x": 150, "y": 60, "rot": 0, "z_layer": 0, "z_order": 9,
             "color_role": "deco", "color_channel": 104, "opacity": 0.35,
             "collision": "none"}
        ],
        "triggers": []
    })";
    SpawnLevel level = SpawnLevel::from_json(gd_json::Value::parse(json));
    auto obs = level.to_obstacles();
    check(obs.size() == 2, "chỉ 2 vật cản chặn (deco none bị bỏ)");
    check(obs[0].type == ObstacleType::Solid, "khối -> Solid");
    check(obs[1].type == ObstacleType::Hazard, "gai -> Hazard");
    // khối 30x30 ở (30,0): AABB (15,-15)-(45,15)
    check(obs[0].box.xmin == 15.0F && obs[0].box.xmax == 45.0F, "AABB khối đúng");
    check(obs[0].box.ymin == -15.0F && obs[0].box.ymax == 15.0F, "AABB khối đúng Y");
    // gai 30x12 ở (90,-6): AABB (75,-12)-(105,0)
    check(obs[1].box.xmin == 75.0F && obs[1].box.ymin == -12.0F, "AABB gai đúng");
}

void test_json_roundtrip() {
    std::printf("--- json roundtrip ---\n");
    gd_json::Value v = gd_json::Value::parse(R"({"a":[1,2.5,"x",true,null],"n":-3e2})");
    std::string dumped = v.dump();
    gd_json::Value back = gd_json::Value::parse(dumped);
    check(back.dump() == dumped, "dump->parse ổn định (cùng chuỗi chuẩn)");
    check(back.at("a").array().size() == 5, "array 5 phần tử");
    check(back.at("n").as_int() == -300, "số mũ -3e2 -> -300");
}

int main() {
    test_from_json_ok();
    test_gd_string();
    test_spawn_commands();
    test_obstacles_for_bot();
    test_json_roundtrip();

    std::printf("\n=== %d checks, %d failures ===\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}