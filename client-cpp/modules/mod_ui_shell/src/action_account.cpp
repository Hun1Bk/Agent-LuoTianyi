#include "ui_controller.hpp"
#include <agentluo/contracts/auth.hpp>
#include <agentluo/contracts/base.hpp>

namespace agentluo::ui_shell {
Json UiShellController::accept_agreement(const std::shared_ptr<IAuthService>& auth) {

    if (gated_action_.empty())
        throw std::runtime_error("no agreement pending");
    if (auth->server_url() != gated_server_)
        throw std::runtime_error("auth server changed; log in again before accepting");
    const auto retry = gated_action_;
    auto original = gated_args_;
    if (retry == "auth.register") {
        original["accepted"] = true;
        original["agreement_version"] = agreement_.version;
    } else {
        Json credential;
        if (retry == "auth.auto_login" && !original.value("login_token", std::string{}).empty())
            credential = {{"kind", "auto_login"},
                          {"username", original.value("username", "")},
                          {"token", original["login_token"]}};
        else {
            if (original.value("password", std::string{}).empty())
                throw std::runtime_error("agreement needs a password: enter credentials and log in again");
            credential = {
                {"kind", "password"}, {"username", original.value("username", "")}, {"password", original["password"]}};
        }
        try {
            await(auth->accept_agreement(
                {{"accepted", true}, {"agreement_version", agreement_.version}, {"credential", credential}}));
        } catch (const ProtocolError& error) {
            if (error.code != "AGREEMENT_CHANGED" && !(error.status == 403 && error.code == "AGREEMENT_REQUIRED"))
                throw;
            agreement_ = await(auth->agreement());
            update([&](Json& snapshot) {
                snapshot["agreement"] = {{"version", agreement_.version}, {"content", agreement_.content}};
            });
            return {{"agreement_required", true}, {"version", agreement_.version}};
        }
    }
    return auth_action(retry, std::move(original));
}
Json UiShellController::request_auth(const std::shared_ptr<IAuthService>& auth,
                                     const std::string& action,
                                     Json& payload) {
    Json result;
    if (action == "auth.login") {
        const auto tokens = await(auth->login(payload.value("server_url", auth->server_url()),
                                              payload.value("username", ""),
                                              payload.value("password", "")));
        result = {{"user_id", tokens.user_id}};
    } else if (action == "auth.auto_login") {
        if (auto tokens = auth->tokens()) {
            payload["username"] = tokens->user_id;
            payload["login_token"] = tokens->login_token;
        }
        const auto tokens =
            payload.value("login_token", std::string{}).empty()
                ? await(auth->refresh_message_token())
                : await(auth->auto_login(payload.value("username", ""), payload["login_token"].get<std::string>()));
        result = {{"user_id", tokens.user_id}};
    } else if (action == "auth.register") {
        if (payload.contains("server_url") && payload["server_url"] != auth->server_url())
            throw std::runtime_error("registration uses auth server; apply URL with Login first");
        result = await(auth->register_account({{"username", payload.value("username", "")},
                                               {"password", payload.value("password", "")},
                                               {"invite_code", payload.value("invite_code", "")},
                                               {"agreement_version", payload.value("agreement_version", "")},
                                               {"accepted", payload.value("accepted", false)}}));
    } else if (action == "auth.reset") {
        if (payload.contains("server_url") && payload["server_url"] != auth->server_url())
            throw std::runtime_error("password reset uses auth server; apply URL with Login first");
        result = await(auth->reset_account({{"invite_code", payload.value("invite_code", "")},
                                            {"new_username", payload.value("username", "")},
                                            {"new_password", payload.value("password", "")}}));
    } else
        throw std::invalid_argument("unknown auth action");

    return result;
}
Json UiShellController::auth_action(const std::string& action, Json payload) {
    auto auth = require<IAuthService>();
    if (action == "auth.accept") {
        return accept_agreement(auth);
    }
    try {
        auto result = request_auth(auth, action, payload);
        gated_action_.clear();
        gated_args_ = Json{};
        update([&](Json& snapshot) {
            snapshot["agreement_required"] = false;
            snapshot["auth_result"] = result;
        });
        shell_->set_plugin_visible("builtin.auth", false);
        return result;
    } catch (const ProtocolError& error) {
        if ((error.status == 403 && error.code == "AGREEMENT_REQUIRED") || error.code == "AGREEMENT_CHANGED") {
            // 仅在文档成功获取后才提交对应门控状态。
            auto document = await(auth->agreement());
            gated_action_ = action;
            gated_args_ = payload;
            gated_server_ = auth->server_url();
            agreement_ = std::move(document);
            update([&](Json& snapshot) {
                snapshot["agreement_required"] = true;
                snapshot["agreement"] = {{"version", agreement_.version}, {"content", agreement_.content}};
            });
            shell_->set_plugin_visible("builtin.auth", true);
            return {{"agreement_required", true}, {"version", agreement_.version}};
        }
        throw;
    }
}
Json UiShellController::ui_action(const std::string& action, const Json& payload) {
    const auto plugin_id = [&] {
        return payload.at("plugin_id").get<std::string>();
    };

    auto& shell = *shell_;
    if (action == "ui.plugin_action") {
        if (!payload.empty()) {
            const auto name = payload.at("action_id").get<std::string>();
            shell.dispatch_plugin_action(plugin_id(), name, payload.value("payload", Json::object()));
        }
        std::lock_guard lock(state_->mutex_);
        return state_->value_.value("last_plugin_action", Json::object());
    }
    if (action == "ui.list_plugins")
        return shell.list_plugins();
    if (action == "ui.export_layout") {
        auto value = shell.export_layout_config();
        update([&](Json& snapshot) {
            snapshot["layout_export"] = value;
        });
        return value;
    }
    if (action == "ui.set_visible")
        shell.set_plugin_visible(plugin_id(), payload.at("visible").get<bool>());
    else if (action == "ui.set_order")
        shell.set_plugin_order(plugin_id(), payload.at("order").get<int>());
    else if (action == "ui.set_slot")
        shell.set_plugin_slot(plugin_id(), payload.at("slot").get<UiSlot>());
    else if (action == "ui.set_layout")
        shell.apply_layout_config(payload);
    else if (action == "ui.save_layout")
        shell.save_layout_config();
    else if (action == "ui.apply_preset")
        shell.apply_layout_preset(payload.at("preset").get<std::string>());
    else if (action == "ui.set_theme")
        shell.set_theme(payload.at("theme").get<std::string>());
    else if (action == "ui.open_drawer")
        shell.open_drawer(plugin_id());
    else if (action == "ui.close_drawer")
        shell.close_drawer();
    else if (action == "ui.register_json_plugin") {
        const bool loaded = payload.contains("path")
                                ? shell.load_declarative_plugin_file(payload.at("path").get<std::string>())
                                : shell.load_declarative_plugin_json(payload.at("manifest"));
        if (!loaded)
            throw std::invalid_argument("invalid declarative UI plugin");
    } else
        throw std::invalid_argument("unknown UI action");
    return {{"ok", true}};
}
Json UiShellController::settings_action(const std::string& action, const Json& payload) {
    if (action == "settings.auto_theme") {
        shell_->apply_layout_config({{"auto_theme_from_light_sensor", payload.at("value")}});
        return {{"ok", true}};
    }
    if (action == "settings.light_threshold") {
        shell_->apply_layout_config(
            {{"light_sensor_dark_threshold_lux", std::stod(payload.at("lux").get<std::string>())}});
        return {{"ok", true}};
    }
    if (action == "settings.layout_field") {
        shell_->apply_layout_config({{"layout", {{payload.at("key").get<std::string>(), payload.at("value")}}}});
        return {{"ok", true}};
    }

    throw std::invalid_argument("unknown UI action: " + action);
}
} // namespace agentluo::ui_shell
