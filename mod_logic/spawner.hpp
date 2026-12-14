// spawner.hpp — chuyển JSON {objects, triggers} thành chuỗi object GD / lệnh
// spawn cho LevelEditorLayer (thuần C++20, KHÔNG UI).
//
// LƯU Ý LUỒNG CHẠY: toàn bộ hàm ở đây là PURE (không đụng Cocos node). Việc
// tạo GameObject thật cho LevelEditorLayer PHẢI chạy trên main thread
// (GD chỉ an toàn đọc/sửa level từ main thread) — caller (UI/mods) gọi
// to_spawn_commands() ở worker rồi apply kết quả trên main thread.

#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "json.hpp"
#include "raycast_bot.hpp"

namespace gd_logics {

// Khoá chuỗi object GD (định dạng key,value phẳng, object ngăn cách bởi ';').
// 1=x, 2=y, 6=rotation, 24=z-layer, 25=z-order, 21=colour channel, 57=groups
inline constexpr const char* kGdKeyX = "1";
inline constexpr const char* kGdKeyY = "2";
inline constexpr const char* kGdKeyRot = "6";
inline constexpr const char* kGdKeyZLayer = "24";
inline constexpr const char* kGdKeyZOrder = "25";
inline constexpr const char* kGdKeyColour = "21";
inline constexpr const char* kGdKeyGroups = "57";
inline constexpr const char* kGdKeyDuration = "28";

struct GdObject {
    int id = 0;
    float x = 0.0F;
    float y = 0.0F;
    float rot = 0.0F;
    int z_layer = 10;
    int z_order = 0;
    int colour_channel = 1;
    float opacity = 1.0F;
    std::optional<int> group;   // GD cho phép NHIỀU group; backend cấp 1 nhóm
    std::string color_role;     // outline|fill|hazard|deco
    std::string collision;      // hazard|solid|portal|none
};

struct GdTrigger {
    std::string type;           // move|pulse|alpha|camera
    float x = 0.0F;
    float y = 0.0F;
    int target_group = 0;       // 0 = không nhóm
    gd_json::Value params;      // macro params của trigger
};

struct SpawnLevel {
    std::vector<GdObject> objects;
    std::vector<GdTrigger> triggers;

    // Parse từ JSON backend:  {"objects": [...], "triggers": [...]}
    static SpawnLevel from_json(const gd_json::Value& root);

    // Chuỗi object GD phẳng (object ngăn cách ';', key/value ngăn cách ',').
    std::string to_gd_string() const;

    // Lệnh spawn từng object/trigger dạng văn bản rõ ràng, dễ log/debug và
    // dễ map sang LevelEditorLayer. ÁP DỤNG TRÊN MAIN THREAD.
    std::vector<std::string> to_spawn_commands() const;

    // Hitbox AABB của các object CHẶN (Hazard/Solid/Portal) cho raycast bot.
    std::vector<Obstacle> to_obstacles() const;
};

// Kích thước hitbox (w, h) theo object id GD — đo tinh chỉnh trong editor.
std::pair<float, float> hitbox_size(int object_id);

// Id trigger GD tương ứng với macro type của chúng ta.
int trigger_gd_object_id(const std::string& type);

// Trả lỗi logic nghiêm trọng khi spawner không parse được dữ liệu.
struct SpawnError {
    std::string message;
};

}  // namespace gd_logics