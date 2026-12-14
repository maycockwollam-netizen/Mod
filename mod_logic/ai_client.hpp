// ai_client.hpp — HTTP client gọi backend GD Composer (Geode v6).
// Dùng geode::utils::web::WebRequest (postSync/getSync) trên worker thread;
// kết quả trả về callback chạy trên MAIN THREAD qua queueInMainThread.

#pragma once

#include <functional>
#include <string>

#include <Geode/utils/web.hpp>
#include <matjson.hpp>

namespace gd_mod_net {

struct BackendTestResult {
    bool ok = false;
    std::string provider;
    std::string model;
    float latency_ms = -1.0F;
    std::string reply;
    std::string error;
};

struct BackendChatResult {
    bool ok = false;
    std::string reply_vi;      // tóm tắt tiếng Việt có dấu
    matjson::Value objects;    // mảng object phẳng
    matjson::Value triggers;   // mảng trigger phẳng
    std::string error;
};

using JsonCallback = std::function<void(matjson::Value data, std::string error)>;

class AiClient {
public:
    explicit AiClient(std::string base_url = "http://127.0.0.1:8000");
    void setBaseUrl(std::string url) { base_url_ = std::move(url); }
    const std::string& baseUrl() const { return base_url_; }

    // GET /providers
    void fetchProviders(JsonCallback cb) const;
    // POST /config  body: {provider, api_key, base_url, model}
    void postConfig(matjson::Value const& config, JsonCallback cb) const;
    // POST /config/test
    void testConfig(matjson::Value const& body, std::function<void(BackendTestResult)> cb) const;
    // POST /chat
    void chat(std::string prompt, double cursor_x, std::string theme,
              std::function<void(BackendChatResult)> cb) const;

private:
    std::string base_url_;

    // Gửi request ĐỒNG BỘ (worker thread) và trả web::WebResponse.
    geode::utils::web::WebResponse syncRequest(std::string const& method,
                                               std::string const& path,
                                               matjson::Value const& body,
                                               bool has_body) const;
    static std::string urlJoin(std::string const& base, std::string const& path);
};

}  // namespace gd_mod_net
