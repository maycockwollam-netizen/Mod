// spawner.cpp — cài đặt chuyển đổi JSON -> GD object string / spawn lệnh.

#include "spawner.hpp"

#include <cstdio>
#include <sstream>
#include <stdexcept>
#include <string>

namespace gd_logics {

namespace {

// Bảng hitbox (w, h) cho object id quen thuộc. Cùng bảng với backend/compiler.py
// để bot raycast và validation nhất quán hai phía.
struct HitboxEntry {
    int id;
    float w, h;
};
constexpr HitboxEntry kHitbox[] = {
    {1, 30.0F, 12.0F},   // spike
    {2, 60.0F, 24.0F},   // spike lớn
    {3, 30.0F, 12.0F},   // spike
    {8, 30.0F, 30.0F},   // khối solid
};

std::string fmt_float(float v) {
    char buf[24];
    // Bỏ bớt chữ số thừa: in dạng %g để "120.5" không thành "120.500000".
    std::snprintf(buf, sizeof buf, "%g", static_cast<double>(v));
    return buf;
}

ObstacleType collision_to_type(const std::string& c) {
    if (c == "hazard") return ObstacleType::Hazard;
    if (c == "solid") return ObstacleType::Solid;
    if (c == "portal") return ObstacleType::Portal;
    return ObstacleType::None;
}

}  // namespace

std::pair<float, float> hitbox_size(int object_id) {
    for (const auto& s : kHitbox) {
        if (s.id == object_id) return {s.w, s.h};
    }
    return {30.0F, 30.0F};  // default cho object lạ
}

int trigger_gd_object_id(const std::string& type) {
    if (type == "move") return 901;
    if (type == "pulse") return 1006;
    if (type == "alpha") return 1007;
    if (type == "camera") return 1064;
    return 0;
}

SpawnLevel SpawnLevel::from_json(const gd_json::Value& root) {
    SpawnLevel out;

    if (const gd_json::Value* arr = root.find("objects")) {
        for (const auto& item : arr->array()) {
            GdObject o;
            o.id = static_cast<int>(item.int_or("id", 0));
            o.x = static_cast<float>(item.number_or("x", 0.0));
            o.y = static_cast<float>(item.number_or("y", 0.0));
            o.rot = static_cast<float>(item.number_or("rot", 0.0));
            o.z_layer = static_cast<int>(item.int_or("z_layer", 10));
            o.z_order = static_cast<int>(item.int_or("z_order", 0));
            o.colour_channel = static_cast<int>(item.int_or("color_channel", 1));
            o.opacity = static_cast<float>(item.number_or("opacity", 1.0));
            o.color_role = item.string_or("color_role");
            o.collision = item.string_or("collision");
            if (const gd_json::Value* g = item.find("group")) {
                if (g->is_number()) o.group = static_cast<int>(g->as_int());
            }
            out.objects.push_back(std::move(o));
        }
    }

    if (const gd_json::Value* arr = root.find("triggers")) {
        for (const auto& item : arr->array()) {
            GdTrigger t;
            t.type = item.string_or("type");
            t.x = static_cast<float>(item.number_or("x", 0.0));
            t.y = static_cast<float>(item.number_or("y", 0.0));
            t.target_group = static_cast<int>(item.int_or("target_group", 0));
            if (const gd_json::Value* p = item.find("params")) {
                t.params = *p;
            }
            out.triggers.push_back(std::move(t));
        }
    }
    return out;
}

std::string SpawnLevel::to_gd_string() const {
    std::ostringstream out;
    bool first = true;

    for (const GdObject& o : objects) {
        if (!first) out << ';';
        first = false;
        out << o.id
            << ',' << kGdKeyX << ',' << fmt_float(o.x)
            << ',' << kGdKeyY << ',' << fmt_float(o.y)
            << ',' << kGdKeyRot << ',' << fmt_float(o.rot)
            << ',' << kGdKeyZLayer << ',' << o.z_layer
            << ',' << kGdKeyZOrder << ',' << o.z_order
            << ',' << kGdKeyColour << ',' << o.colour_channel;
        if (o.group) {
            out << ',' << kGdKeyGroups << ',' << *o.group;
        }
    }

    // Trigger đi sau, cũng trong cùng chuỗi phẳng (object GD là trigger).
    for (const GdTrigger& t : triggers) {
        if (!first) out << ';';
        first = false;
        out << trigger_gd_object_id(t.type)
            << ',' << kGdKeyX << ',' << fmt_float(t.x)
            << ',' << kGdKeyY << ',' << fmt_float(t.y)
            << ',' << kGdKeyGroups << ',' << t.target_group;
        if (const gd_json::Value* dur = t.params.find("duration")) {
            out << ',' << kGdKeyDuration << ',' << fmt_float(
                static_cast<float>(dur->as_number()));
        }
    }
    return out.str();
}

std::vector<std::string> SpawnLevel::to_spawn_commands() const {
    std::vector<std::string> cmds;
    cmds.reserve(objects.size() + triggers.size());

    for (const GdObject& o : objects) {
        std::ostringstream s;
        s << "spawn id=" << o.id
          << " x=" << fmt_float(o.x)
          << " y=" << fmt_float(o.y)
          << " rot=" << fmt_float(o.rot)
          << " zlayer=" << o.z_layer
          << " zorder=" << o.z_order
          << " colour=" << o.colour_channel
          << " opacity=" << fmt_float(o.opacity)
          << " group=" << (o.group ? std::to_string(*o.group) : "0")
          << " collision=" << o.collision;
        cmds.push_back(s.str());
    }

    for (const GdTrigger& t : triggers) {
        std::ostringstream s;
        s << "trigger type=" << t.type
          << " x=" << fmt_float(t.x)
          << " y=" << fmt_float(t.y)
          << " target_group=" << t.target_group
          << " gd_id=" << trigger_gd_object_id(t.type);
        cmds.push_back(s.str());
    }
    return cmds;
}

std::vector<Obstacle> SpawnLevel::to_obstacles() const {
    std::vector<Obstacle> out;
    out.reserve(objects.size());
    for (const GdObject& o : objects) {
        ObstacleType type = collision_to_type(o.collision);
        if (type == ObstacleType::None) continue;
        auto [hw, hh] = hitbox_size(o.id);
        AABB box{
            o.x - hw * 0.5F, o.y - hh * 0.5F,
            o.x + hw * 0.5F, o.y + hh * 0.5F,
        };
        out.push_back({box, type});
    }
    return out;
}

}  // namespace gd_logics