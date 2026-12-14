// ai_client.hpp — HTTP client bất đồng bộ gọi backend GD Composer.
//
// CHỈ BIÊN DỊCH TRONG MOD GEODE THẬT (cần <geode.utils.web> và matjson).
// Dùng geode::utils::web::WebRequest + async::TaskHolder<web::WebResponse>;
// mọi kết quả trả về qua callback sạch sẽ (chạy trên main thread — Geode
// listener mặc định vậy, an toàn cho UI/mods).
//
// Các endpoint: GET /providers, POST /config, POST /config/test, POST /chat.

#pragma once

#include <functional>
#include <string>

#include <geode/utils/web.hpp>
#include <matjson.hpp>

namespace gd_mod_net {

struct BackendTestResult {
    bool ok = false;
    std::string provider;
    std::string model;
    std::string latency_ms = "-";
    std::string reply;
    std::string error;
};

struct BackendChatResult {
    bool ok = false;
    std::string reply_vi;      // tóm tắt tiếng Việt có dấu
    matjson::Value objects;    // mảng object phẳng (toạ độ tuyệt đối)
    matjson::Value triggers;   // mảng trigger phẳng
    std::string error;
};

// Callback nhận dữ liệu JSON + chuỗi lỗi (rỗng nếu thành công).
using JsonCallback = std::function<void(matjson::Value data, std::string error)>;

class AiClient {
public:
    explicit AiClient(std::string base_url = "http://127.0.0.1:8000");

    void setBaseUrl(std::string url) { base_url_ = std::move(url); }
    const std::string& baseUrl() const { return base_url_; }

    // GET /providers -> {"providers": {...}}
    void fetchProviders(JsonCallback cb) const;

    // POST /config   body: {provider, api_key, base_url, model}
    void postConfig(const matjson::Value& config, JsonCallback cb) const;

    // POST /config/test body: {provider?, api_key?, base_url?, model?, prompt?}
    void testConfig(const matjson::Value& body, std::function<void(BackendTestResult)> cb) const;

    // POST /chat body: {prompt, cursor_x, theme, history}
    void chat(
        const std::string& prompt,
        double cursor_x,
        const std::string& theme,
        const matjson::Value& history,
        std::function<void(BackendChatResult)> cb
    ) const;

private:
    std::string base_url_;

    // Dựng WebRequest chung: method + body JSON + header content-type.
    geode::utils::web::WebRequest makeJsonRequest(
        const std::string& method,
        const std::string& path,
        const matjson::Value& body,
        bool has_body
    ) const;

    static std::string urlJoin(const std::string& base, const std::string& path);
};

}  // namespace gd_mod_net