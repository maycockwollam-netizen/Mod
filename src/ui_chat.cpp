// ui_chat.cpp — bridge UI + AiClient (Geode native, không ImGui).
#include "ui_chat.hpp"
#include "ai_client.hpp"
using namespace geode::prelude;

namespace gd_composer {
// Cờ bot (đọc từ PlayLayer hook)
bool g_bot_enabled = false;
bool g_bot_debug = false;

void toggleUI() {
    // Đơn giản: gửi một câu mẫu để test pipeline; UI đầy đủ sẽ bổ sung sau.
    static gd_mod_net::AiClient client;
    client.chat("Tao Extreme Demon 120 giay", 0.0, "dark_blue",
        [](gd_mod_net::BackendChatResult r) {
            log::info("GDComposer reply_vi: {}", r.reply_vi);
        });
}
}  // namespace gd_composer
