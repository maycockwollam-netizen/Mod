#pragma once
namespace gd_composer {
    // Mở/đóng bảng điều khiển 3 tab.
    void toggleUI();
    // Trạng thái bot (đọc từ PlayLayer).
    extern bool g_bot_enabled;
    extern bool g_bot_debug;
    extern float g_wave_sensitivity;   // nhân độ nhạy ngưỡng Wave
}
