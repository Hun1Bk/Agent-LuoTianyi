/**
 * 依赖私有 HTTP、网络与会话组件，执行 Host/Origin 校验、配对认证、状态路由与远程控制。
 */
#pragma once

#include <agentluo/contracts/auth.hpp>
#include <agentluo/contracts/device_health.hpp>
#include <agentluo/contracts/json.hpp>
#include <agentluo/contracts/ui_shell.hpp>
#include <agentluo/kernel/module.hpp>
#include <arpa/inet.h>
#include <chrono>
#include <cstdint>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include "http.hpp"
#include "network.hpp"
#include "pair_page.hpp"
#include "secrets.hpp"
#include "state.hpp"

namespace agentluo::pairing_detail {
class PairingHttpHandler {
    std::shared_ptr<PairingState> state_;
    int port_;
    std::uint32_t bound_;
    ModuleContext* context_{};

    bool valid_host(const HttpRequest& request) const {
        const auto found = request.headers_.find("host");
        if (found == request.headers_.end())
            return false;
        const auto suffix = ":" + std::to_string(port_);
        const auto& host = found->second;
        if (!host.ends_with(suffix))
            return false;
        in_addr address{};
        const auto text = host.substr(0, host.size() - suffix.size());
        if (::inet_pton(AF_INET, text.c_str(), &address) != 1)
            return false;
        if (!PairingNetwork{}.has_assigned_address(address.s_addr) || (bound_ && bound_ != address.s_addr))
            return false;
        if (!is_loopback_address(address.s_addr) && !is_private_address(address.s_addr))
            return false;
        if (const auto origin = request.headers_.find("origin");
            origin != request.headers_.end() && origin->second != "http://" + host)
            return false;
        const auto site = request.headers_.find("sec-fetch-site");
        return site == request.headers_.end() || site->second != "cross-site";
    }

    static bool has_json_content_type(const HttpRequest& request) {
        const auto type = request.headers_.find("content-type");
        return type != request.headers_.end() &&
               lowercase(trim(type->second.substr(0, type->second.find(';')))) == "application/json";
    }

    static bool is_valid_preset(const std::string& preset) {
        return preset == "voice" || preset == "rail_left" || preset == "bottom_dock" || preset == "zen";
    }

    static bool is_valid_theme(const std::string& theme) {
        return theme == "light_tianyi" || theme == "dark_moonlight";
    }

    std::string handle_status() const {
        // 仅返回明确允许的字段，避免泄露配对码、二维码、身份与凭据。
        const auto status = state_->status();
        Json payload{{"device", {{"service", "pairing"}, {"running", status["running"]}, {"paired", status["paired"]}}}};
        if (context_) {
            if (const auto auth = context_->services().find<IAuthService>()) {
                try {
                    const auto tokens = auth->tokens();
                    payload["auth"] = {{"available", true},
                                       {"authenticated", tokens.has_value()},
                                       {"server_url", auth->server_url()},
                                       {"user_id", tokens ? tokens->user_id : std::string{}}};
                } catch (const std::exception&) {
                    payload["auth"] = {{"available", false}};
                }
            }
            if (const auto health = context_->services().find<IDeviceHealthService>()) {
                try {
                    const auto snap = health->snapshot();
                    payload["health"] = {{"available", true},
                                         {"has_temp", snap.has_temp},
                                         {"soc_temp_celsius", snap.soc_temp_celsius},
                                         {"has_ram", snap.has_ram},
                                         {"mem_available_kib", snap.mem_available_kib},
                                         {"mem_total_kib", snap.mem_total_kib},
                                         {"has_disk", snap.has_disk},
                                         {"disk_available_bytes", snap.disk_available_bytes},
                                         {"alsa_devices_present", snap.alsa_devices_present}};
                } catch (const std::exception&) {
                    payload["health"] = {{"available", false}};
                }
            }
            if (const auto ui = context_->services().find<IUiShellService>()) {
                try {
                    std::string layout_mode = "rail";
                    std::string dock_position = "left";
                    std::string navigation = "dock";
                    const auto cfg = ui->export_layout_config();
                    if (cfg.contains("layout") && cfg["layout"].is_object()) {
                        const auto& layout = cfg["layout"];
                        layout_mode = layout.value("layout_mode", layout_mode);
                        dock_position = layout.value("dock_position", dock_position);
                        navigation = layout.value("navigation", navigation);
                    }
                    payload["ui"] = {{"available", true},
                                     {"layout_mode", layout_mode},
                                     {"dock_position", dock_position},
                                     {"navigation", navigation},
                                     {"theme", ui->current_theme()}};
                } catch (const std::exception&) {
                    payload["ui"] = {{"available", false}};
                }
            }
        }
        return response(200, payload.dump());
    }

    std::string handle_auth_login(const HttpRequest& request) const {
        if (!has_json_content_type(request))
            return response(400, R"({"error":"application/json required"})");
        const auto auth = context_ ? context_->services().find<IAuthService>() : nullptr;
        if (!auth)
            return response(503, R"({"error":"auth service unavailable"})");
        try {
            const auto data = Json::parse(request.body_);
            if (!data.is_object() || !data.contains("server_url") || !data["server_url"].is_string() ||
                !data.contains("username") || !data["username"].is_string() || !data.contains("password") ||
                !data["password"].is_string())
                return response(400, R"({"error":"server_url, username and password strings required"})");
            const auto server_url = trim(data["server_url"].get<std::string>());
            const auto username = trim(data["username"].get<std::string>());
            const auto password = data["password"].get<std::string>();
            if (server_url.empty() || username.empty() || password.empty() ||
                (!server_url.starts_with("http://") && !server_url.starts_with("https://")))
                return response(400, R"({"error":"valid server_url, username and password required"})");
            auto future = auth->login(server_url, username, password);
            if (future.wait_for(std::chrono::seconds(8)) != std::future_status::ready)
                return response(504, R"({"ok":false,"error":"login timed out"})");
            const auto tokens = future.get();
            const auto resolved_url = auth->server_url().empty() ? server_url : auth->server_url();
            return response(
                200,
                Json{{"ok", true}, {"user_id", tokens.user_id}, {"server_url", resolved_url}}.dump());
        } catch (const Json::exception&) {
            return response(400, R"({"error":"invalid login JSON"})");
        } catch (const std::exception& error) {
            return response(502, Json{{"ok", false}, {"error", error.what()}}.dump());
        }
    }

    std::string handle_ui_control(const HttpRequest& request) const {
        if (!has_json_content_type(request))
            return response(400, R"({"error":"application/json required"})");
        const auto ui = context_ ? context_->services().find<IUiShellService>() : nullptr;
        if (!ui)
            return response(503, R"({"error":"ui shell service unavailable"})");
        try {
            const auto data = Json::parse(request.body_);
            if (!data.is_object())
                return response(400, R"({"error":"JSON object required"})");
            const bool has_preset = data.contains("preset");
            const bool has_theme = data.contains("theme");
            if (!has_preset && !has_theme)
                return response(400, R"({"error":"preset or theme required"})");
            std::string preset;
            std::string theme;
            if (has_preset) {
                if (!data["preset"].is_string())
                    return response(400, R"({"error":"string preset required"})");
                preset = data["preset"].get<std::string>();
                if (!is_valid_preset(preset))
                    return response(400, R"({"error":"unsupported preset"})");
            }
            if (has_theme) {
                if (!data["theme"].is_string())
                    return response(400, R"({"error":"string theme required"})");
                theme = data["theme"].get<std::string>();
                if (!is_valid_theme(theme))
                    return response(400, R"({"error":"unsupported theme"})");
            }
            if (has_preset)
                ui->apply_layout_preset(preset);
            if (has_theme)
                ui->set_theme(theme);
            ui->save_layout_config();
            Json result{{"ok", true}, {"theme", ui->current_theme()}};
            const auto cfg = ui->export_layout_config();
            if (cfg.contains("layout") && cfg["layout"].is_object()) {
                const auto& layout = cfg["layout"];
                result["layout_mode"] = layout.value("layout_mode", std::string("rail"));
                result["dock_position"] = layout.value("dock_position", std::string("left"));
                result["navigation"] = layout.value("navigation", std::string("dock"));
            }
            return response(200, result.dump());
        } catch (const Json::exception&) {
            return response(400, R"({"error":"invalid UI control JSON"})");
        } catch (const std::invalid_argument& error) {
            return response(400, Json{{"ok", false}, {"error", error.what()}}.dump());
        } catch (const std::exception& error) {
            return response(502, Json{{"ok", false}, {"error", error.what()}}.dump());
        }
    }

  public:
    PairingHttpHandler(std::shared_ptr<PairingState> state,
                       int port,
                       std::uint32_t bound,
                       ModuleContext* context = nullptr)
        : state_(std::move(state)), port_(port), bound_(bound), context_(context) {
    }

    std::string dispatch(const HttpRequest& request) {
        if (!valid_host(request))
            return response(403, R"({"error":"invalid host or origin"})");
        if (request.method_ == "GET" && (request.path_ == "/pair" || request.path_.starts_with("/pair?")))
            return response(200, kPairPage, "text/html");
        if (request.method_ == "POST" && request.path_ == "/pair") {
            try {
                if (!has_json_content_type(request))
                    return response(400, R"({"error":"application/json required"})");
                auto data = Json::parse(request.body_);
                if (!data.is_object() || !data.contains("code") || !data["code"].is_string() ||
                    (data.contains("token") && !data["token"].is_string()))
                    return response(400, R"({"error":"string code and optional token required"})");
                const auto code = data["code"].get<std::string>(), token = data.value("token", std::string{});
                if (code.size() != kPairingCodeDigits || token.size() > kSecretTokenBytes * 2)
                    throw PairingError(401, "invalid pairing credentials");
                return response(200, state_->pair(code, token).dump());
            } catch (const PairingError& error) {
                return response(error.status_, Json{{"error", error.what()}}.dump());
            } catch (const Json::exception&) {
                return response(400, R"({"error":"invalid pairing JSON"})");
            }
        }
        const auto auth = request.headers_.find("authorization");
        if (auth == request.headers_.end() || !auth->second.starts_with("Bearer ") ||
            !state_->authorized(auth->second.substr(7)))
            return response(401, R"({"error":"local session required"})");
        if (request.method_ == "GET" && request.path_ == "/")
            return response(200,
                            "<!doctype html><title>Device</title><h1>Device management</h1>"
                            "<a href=\"/pair\">Pair another session</a>",
                            "text/html");
        if (request.method_ == "GET" && request.path_ == "/api/status")
            return handle_status();
        if (request.method_ == "POST" && request.path_ == "/api/auth/login")
            return handle_auth_login(request);
        if (request.method_ == "POST" && request.path_ == "/api/ui/control")
            return handle_ui_control(request);
        return response(404, R"({"error":"not found"})");
    }
};
} // namespace agentluo::pairing_detail
