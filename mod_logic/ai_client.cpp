// ai_client.cpp — triển khai HTTP client gọi backend GD Composer (Geode v6).

#include "ai_client.hpp"

#include <thread>

#include <Geode/Geode.hpp>

using namespace geode::prelude;

namespace gd_mod_net {

AiClient::AiClient(std::string base_url) : base_url_(std::move(base_url)) {}

std::string AiClient::urlJoin(std::string const& base, std::string const& path) {
    if (!base.empty() && base.back() == '/') {
        return base + (path.front() == '/' ? path.substr(1) : path);
    }
    return base + (path.front() == '/' ? path : "/" + path);
}

geode::utils::web::WebResponse AiClient::syncRequest(
    std::string const& method,
    std::string const& path,
    matjson::Value const& body,
    bool has_body
) const {
    geode::utils::web::WebRequest req;
    req.url(urlJoin(base_url_, path));
    req.header("Content-Type", "application/json");
    if (has_body) {
        req.bodyString(body.dump());
    }
    if (method == "POST") {
        return req.postSync(urlJoin(base_url_, path));
    }
    return req.getSync(urlJoin(base_url_, path));
}

namespace {
std::string bodyText(geode::utils::web::WebResponse const& res) {
    auto str = res.string();
    if (str) return str.unwrap();
    return "";
}
// matjson trong Geode trả Result<...> — unwrap an toàn.
static std::string str_(matjson::Value const& v) {
    return v.isString() ? v.asString().unwrapOr("") : "";
}
static double num_(matjson::Value const& v) {
    return v.isNumber() ? v.asDouble().unwrapOr(0.0) : 0.0;
}
static bool bool_(matjson::Value const& v) {
    return v.isBool() ? v.asBool().unwrapOr(false) : false;
}
}  // namespace

void AiClient::fetchProviders(JsonCallback cb) const {
    std::thread([this, cb = std::move(cb)] {
        auto res = syncRequest("GET", "/providers", matjson::Value(), false);
        auto data = matjson::parse(bodyText(res)).unwrapOr(matjson::Value());
        queueInMainThread([cb = std::move(cb), data = std::move(data)] {
            cb(std::move(data), "");
        });
    }).detach();
}

void AiClient::postConfig(matjson::Value const& config, JsonCallback cb) const {
    std::thread([this, config, cb = std::move(cb)] {
        auto res = syncRequest("POST", "/config", config, true);
        auto data = matjson::parse(bodyText(res)).unwrapOr(matjson::Value());
        queueInMainThread([cb = std::move(cb), data = std::move(data)] {
            cb(std::move(data), "");
        });
    }).detach();
}

void AiClient::testConfig(matjson::Value const& body,
                          std::function<void(BackendTestResult)> cb) const {
    std::thread([this, body, cb = std::move(cb)] {
        auto res = syncRequest("POST", "/config/test", body, true);
        auto data = matjson::parse(bodyText(res)).unwrapOr(matjson::Value());
        BackendTestResult out;
        out.ok = data.contains("ok") && bool_(data["ok"]);
        out.provider = data.contains("provider") && data["provider"].isString()
            ? str_(data["provider"]) : "";
        out.model = data.contains("model") && data["model"].isString()
            ? str_(data["model"]) : "";
        if (data.contains("latency_ms") && data["latency_ms"].isNumber()) {
            out.latency_ms = static_cast<float>(num_(data["latency_ms"]));
        }
        out.reply = data.contains("reply") && data["reply"].isString()
            ? str_(data["reply"]) : "";
        out.error = data.contains("error") && data["error"].isString()
            ? str_(data["error"]) : "";
        queueInMainThread([cb = std::move(cb), out = std::move(out)] { cb(out); });
    }).detach();
}

void AiClient::chat(std::string prompt, double cursor_x, std::string theme,
                    std::function<void(BackendChatResult)> cb) const {
    matjson::Value body;
    body["prompt"] = std::move(prompt);
    body["cursor_x"] = cursor_x;
    body["theme"] = std::move(theme);
    body["history"] = matjson::Value();  // mảng rỗng

    std::thread([this, body = std::move(body), cb = std::move(cb)] {
        auto res = syncRequest("POST", "/chat", body, true);
        auto data = matjson::parse(bodyText(res)).unwrapOr(matjson::Value());
        BackendChatResult out;
        if (data.isObject() && data.contains("reply_vi") && data["reply_vi"].isString()) {
            out.ok = true;
            out.reply_vi = str_(data["reply_vi"]);
            out.objects = data.contains("objects") ? data["objects"] : matjson::Value();
            out.triggers = data.contains("triggers") ? data["triggers"] : matjson::Value();
        } else {
            out.ok = false;
            out.error = data.contains("detail") && data["detail"].isString()
                ? str_(data["detail"]) : bodyText(res);
        }
        queueInMainThread([cb = std::move(cb), out = std::move(out)] { cb(out); });
    }).detach();
}

}  // namespace gd_mod_net
