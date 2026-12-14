// ai_client.cpp — cài đặt HTTP client gọi backend GD Composer.

#include "ai_client.hpp"

#include <geode/loader/Geode.hpp>   // geode::log (chỉ để log lỗi gỡ rối)

namespace gd_mod_net {
namespace {

// Lấy chuỗi từ matjson với quy ước: asString trả rỗng khi sai kiểu.
std::string str(const matjson::Value& v, const std::string& fallback = "") {
    if (v.isString()) return v.asString();
    return fallback;
}

// Buffer body WebResponse thành chuỗi (WebResponse .string() helper quen thuộc).
std::string body_text(const geode::utils::web::WebResponse* res) {
    if (!res) return "";
    return res->string();
}

// Helper bọc chung: gửi request, gọi callback thành công qua listener.
template <typename Callback>
void sendAndListen(
    geode::utils::web::WebRequest&& req,
    Callback&& on_success,
    std::function<void(std::string)> on_error
) {
    // Listen chạy trên MAIN THREAD (mặc định Geode) — an toàn cho UI.
    geode::utils::web::WebRequest* pReq = new geode::utils::web::WebRequest(std::move(req));
    // send() trả về geode::Task<web::WebResponse>; dùng TaskHolder giữ task.
    // (Cú pháp tuỳ bản Geode v5: hoặc `.send().listen(...)`)
    auto task = pReq->send();
    task.listen(
        [pReq, on_success = std::forward<Callback>(on_success)](
            geode::utils::web::WebResponse* res
        ) {
            on_success(res);
            delete pReq;
        },
        [pReq, on_error = std::move(on_error)](std::exception_ptr err) {
            std::string msg = "unknown";
            try {
                std::rethrow_exception(err);
            } catch (const std::exception& e) {
                msg = e.what();
            } catch (...) {
                msg = "lỗi không xác định";
            }
            on_error(msg);
            delete pReq;
        }
    );
}

}  // namespace

AiClient::AiClient(std::string base_url) : base_url_(std::move(base_url)) {}

std::string AiClient::urlJoin(const std::string& base, const std::string& path) {
    if (!base.empty() && base.back() == '/') {
        return base + path.substr(path.front() == '/' ? 1 : 0);
    }
    return base + (path.front() == '/' ? path : '/' + path);
}

geode::utils::web::WebRequest AiClient::makeJsonRequest(
    const std::string& method,
    const std::string& path,
    const matjson::Value& body,
    bool has_body
) const {
    geode::utils::web::WebRequest req;
    req.url(urlJoin(base_url_, path));
    if (has_body) {
        req.bodyString(body.dump());
    }
    req.header("Content-Type", "application/json");
    if (method == "POST") {
        req.post();   // .post() chuyển sang method POST
    }
    return req;
}

void AiClient::fetchProviders(JsonCallback cb) const {
    auto req = makeJsonRequest("GET", "/providers", {}, false);
    sendAndListen(std::move(req),
        [cb](geode::utils::web::WebResponse* res) {
            std::string text = body_text(res);
            matjson::Value data = matjson::parse(text).unwrapOr(matjson::Value());
            cb(std::move(data), "");
        },
        [cb](std::string err) { cb(matjson::Value(), err); }
    );
}

void AiClient::postConfig(const matjson::Value& config, JsonCallback cb) const {
    auto req = makeJsonRequest("POST", "/config", config, true);
    sendAndListen(std::move(req),
        [cb](geode::utils::web::WebResponse* res) {
            std::string text = body_text(res);
            matjson::Value data = matjson::parse(text).unwrapOr(matjson::Value());
            cb(std::move(data), "");
        },
        [cb](std::string err) { cb(matjson::Value(), err); }
    );
}

void AiClient::testConfig(
    const matjson::Value& body,
    std::function<void(BackendTestResult)> cb
) const {
    auto req = makeJsonRequest("POST", "/config/test", body, true);
    sendAndListen(std::move(req),
        [cb](geode::utils::web::WebResponse* res) {
            BackendTestResult out;
            matjson::Value data = matjson::parse(body_text(res)).unwrapOr(matjson::Value());
            out.ok = data.contains("ok") && data["ok"].asBool();
            out.provider = str(data["provider"]);
            out.model = str(data["model"]);
            out.latency_ms = data.contains("latency_ms")
                ? data["latency_ms"].toString() : "-";
            out.reply = str(data["reply"]);
            out.error = str(data["error"]);
            cb(std::move(out));
        },
        [cb](std::string err) {
            BackendTestResult out;
            out.ok = false;
            out.error = std::move(err);
            cb(std::move(out));
        }
    );
}

void AiClient::chat(
    const std::string& prompt,
    double cursor_x,
    const std::string& theme,
    const matjson::Value& history,
    std::function<void(BackendChatResult)> cb
) const {
    matjson::Value body = matjson::Object();
    body["prompt"] = prompt;
    body["cursor_x"] = cursor_x;
    body["theme"] = theme;
    body["history"] = history;

    auto req = makeJsonRequest("POST", "/chat", body, true);
    sendAndListen(std::move(req),
        [cb](geode::utils::web::WebResponse* res) {
            BackendChatResult out;
            matjson::Value data = matjson::parse(body_text(res)).unwrapOr(matjson::Value());
            if (data.isObject() && data.contains("reply_vi")) {
                out.ok = true;
                out.reply_vi = str(data["reply_vi"]);
                out.objects = data["objects"];   // mảng object
                out.triggers = data["triggers"]; // mảng trigger
            } else {
                out.ok = false;
                out.error = str(data["detail"]);
            }
            cb(std::move(out));
        },
        [cb](std::string err) {
            BackendChatResult out;
            out.ok = false;
            out.error = std::move(err);
            cb(std::move(out));
        }
    );
}

}  // namespace gd_mod_net