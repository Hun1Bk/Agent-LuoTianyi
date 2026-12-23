#include "ui_controller.hpp"
#include "action_dispatch.hpp"
#include <agentluo/contracts/chat.hpp>
#include <agentluo/contracts/live2d.hpp>
#include <agentluo/contracts/system.hpp>

namespace agentluo::ui_shell {
void UiShellController::execute_owner_action(const Job& job) {
    if (job.action_ == "gui.panel") {
        const auto name = job.payload_.at("name").get<std::string>();
        update([&](Json& snapshot) {
            if (!snapshot["panels"].contains(name))
                throw std::invalid_argument("unknown panel");
            snapshot["panels"][name] = job.payload_.at("expanded").get<bool>();
        });
    } else if (job.action_ == "live2d.expression")
        require<ILive2DService>()->set_expression(job.payload_.at("name").get<std::string>());
    else if (job.action_ == "live2d.transparent")
        require<ILive2DService>()->set_transparent_background(job.payload_.at("value").get<bool>());
    else if (job.action_ == "display.transparent") {
        if (auto display = services_.find<IDisplayHost>())
            display->set_transparent(job.payload_.at("value").get<bool>());
        else
            require<ILive2DService>()->set_transparent_background(job.payload_.at("value").get<bool>());
    } else
        throw std::invalid_argument("unknown owner action");
    finish(job, {{"ok", true}});
}
Json UiShellController::execute(const std::string& action, const Json& payload) {
    return dispatch_action(action, [&](ActionDomain domain) -> Json {
        switch (domain) {
        case ActionDomain::ui:
            return ui_action(action, payload);
        case ActionDomain::settings:
            return settings_action(action, payload);
        case ActionDomain::sensor:
            if (!services_.contains(ILocalIpcService::kServiceId))
                throw std::runtime_error("local IPC not loaded");
            events_.publish(UiPluginActionEvent{"builtin.sensors", "gateway.set", payload});
            return {{"queued", true}}; // 设备状态仅在收到网关 SensorEvent 时改变。
        case ActionDomain::quick_prompts:
            return quick_prompts_action();
        case ActionDomain::message_playback:
            return play_message_action(action, payload);
        case ActionDomain::replay:
            return replay_action(action);
        case ActionDomain::cache:
            return cache_action(action, payload);
        case ActionDomain::client_llm:
            return configure_client_llm(payload);
        case ActionDomain::data:
            return data_action(action, payload);
        case ActionDomain::pairing:
            return pairing_action(action, payload);
        case ActionDomain::auth:
            return auth_action(action, payload);
        case ActionDomain::history:
            return history_action(payload);
        case ActionDomain::chat_connection: {
            auto chat = require<IChatService>();
            chat->connect();
            return {{"queued", true}};
        }
        case ActionDomain::chat_send:
            return chat_send_action(action, payload);
        case ActionDomain::audio_recording:
            return record_audio_action();
        case ActionDomain::call:
            return call_action(action, payload);
        case ActionDomain::dynamics:
            return dynamics_action(action, payload);
        case ActionDomain::unknown:
            break;
        }
        throw std::invalid_argument("unknown UI action: " + action);
    });
}
} // namespace agentluo::ui_shell
