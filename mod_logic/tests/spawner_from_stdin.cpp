// spawner_from_stdin.cpp — đọc JSON {objects, triggers} từ stdin và in tóm tắt.
// Dùng để pytest xác minh JSON do Python sinh KHỚP với SpawnLevel::from_json.
//   g++ -std=c++20 -O2 spawner_from_stdin.cpp ../spawner.cpp ../raycast_bot.cpp -o build/spawner_from_stdin
//   cat level.json | build/spawner_from_stdin
// Output: "objects=N triggers=M obstacles=K hazards=H"

#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>

#include "../spawner.hpp"

using namespace gd_logics;

int main() {
    std::ostringstream ss;
    ss << std::cin.rdbuf();
    try {
        gd_json::Value root = gd_json::Value::parse(ss.str());
        SpawnLevel level = SpawnLevel::from_json(root);
        auto obstacles = level.to_obstacles();
        std::size_t hazards = 0;
        for (const auto& o : obstacles) {
            if (o.type == ObstacleType::Hazard) ++hazards;
        }
        std::printf("objects=%zu triggers=%zu obstacles=%zu hazards=%zu\n",
                    level.objects.size(), level.triggers.size(),
                    obstacles.size(), hazards);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}