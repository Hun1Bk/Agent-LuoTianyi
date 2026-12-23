#pragma once
#include <string_view>

namespace agentluo::ui_shell {
enum class ActionDomain {
    ui,
    settings,
    sensor,
    quick_prompts,
    message_playback,
    replay,
    cache,
    client_llm,
    data,
    pairing,
    auth,
    history,
    chat_connection,
    chat_send,
    audio_recording,
    call,
    dynamics,
    owner,
    control,
    unknown,
};
constexpr ActionDomain action_domain(std::string_view action) noexcept {
    if (action.starts_with("ui."))
        return ActionDomain::ui;
    if (action.starts_with("settings."))
        return ActionDomain::settings;
    if (action == "gui.unload" || action.starts_with("module."))
        return ActionDomain::control;
    if (action == "gui.panel" || action == "display.transparent" || action.starts_with("live2d."))
        return ActionDomain::owner;
    if (action == "sensors.switch")
        return ActionDomain::sensor;
    if (action == "chat.prompts")
        return ActionDomain::quick_prompts;
    if (action == "chat.play_tts" || action == "chat.play_voice")
        return ActionDomain::message_playback;
    if (action.starts_with("replay."))
        return ActionDomain::replay;
    if (action.starts_with("cache."))
        return ActionDomain::cache;
    if (action == "client_llm.configure")
        return ActionDomain::client_llm;
    if (action.starts_with("data."))
        return ActionDomain::data;
    if (action.starts_with("pairing."))
        return ActionDomain::pairing;
    if (action.starts_with("auth."))
        return ActionDomain::auth;
    if (action == "chat.history")
        return ActionDomain::history;
    if (action == "chat.connect")
        return ActionDomain::chat_connection;
    if (action == "chat.send_text" || action == "chat.send_image" || action == "chat.send_recording" ||
        action == "chat.test_voice" || action == "call.inject_voice")
        return ActionDomain::chat_send;
    if (action == "audio.record")
        return ActionDomain::audio_recording;
    if (action.starts_with("call."))
        return ActionDomain::call;
    if (action.starts_with("dynamics."))
        return ActionDomain::dynamics;
    return ActionDomain::unknown;
}

enum class ActionExecutor { worker, owner, control };

// Prefix domains keep validation in their handlers, on the required executor.
constexpr ActionExecutor action_executor(ActionDomain domain) noexcept {
    switch (domain) {
    case ActionDomain::ui:
    case ActionDomain::settings:
    case ActionDomain::owner:
        return ActionExecutor::owner;
    case ActionDomain::control:
        return ActionExecutor::control;
    default:
        return ActionExecutor::worker;
    }
}
} // namespace agentluo::ui_shell
