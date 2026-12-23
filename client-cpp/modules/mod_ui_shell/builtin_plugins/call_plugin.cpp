/**
 * 依赖通话服务快照、模块内桥接与共享绘制组件，注册通话浮层：清晰状态条、22px 大字幕、实时声波与防误触大按钮。
 */
#include "builtin_plugins.hpp"
#include <agentluo/contracts/call.hpp>
#include <agentluo/contracts/json.hpp>
#include <agentluo/contracts/ui_layout.hpp>
#include <agentluo/contracts/ui_shell.hpp>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <ui_shell/draw_components.hpp>
#include <ui_shell/imgui_scope.hpp>
#include <ui_shell/ui_icons.hpp>
#include <utility>

namespace agentluo::ui_shell::builtin {
namespace {
struct CallState {
    Json call_;
    bool active_;
    bool connecting_;

    explicit CallState(const Json& snapshot) : call_(snapshot.value("call", Json::object())) {
        const auto state = call_.value("state", "idle");
        active_ = state != "idle" && state != "ended";
        connecting_ = state == "ringing" || state == "connecting" || state == "dialing";
    }
};

class CallTimer {
  public:
    long long elapsed_seconds(const CallState& state) {
        const auto call_id = state.call_.value("id", "");
        if (state.active_ && (!active_ || call_id_ != call_id)) {
            started_at_ = std::chrono::steady_clock::now();
            call_id_ = call_id;
        }
        active_ = state.active_;
        return active_
                   ? std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - started_at_)
                         .count()
                   : 0;
    }

  private:
    std::string call_id_;
    std::chrono::steady_clock::time_point started_at_{};
    bool active_{};
};

void draw_call_status(const UiTheme& theme, const CallState& state, long long elapsed_seconds, float width_px) {
    const float bar_h = std::max(theme.metric("touch_height"), 48.f);
    const auto bounds = detail::draw_card_surface(theme, ImVec2(std::max(120.f, width_px), bar_h));
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRect(bounds.minimum,
                  bounds.maximum,
                  ImGui::GetColorU32(theme.color("border2")),
                  theme.metric("card_rounding"),
                  0,
                  theme.metric("border_width"));

    const float cy = (bounds.minimum.y + bounds.maximum.y) * 0.5f;
    const float pad_x = theme.metric("card_padding_x");
    draw_status_dot(draw,
                    ImVec2(bounds.minimum.x + pad_x + 5.f, cy),
                    5.f,
                    ImGui::GetColorU32(theme.color(state.active_ ? "ok" : "muted")),
                    state.active_);
    char buf[96];
    std::snprintf(buf,
                  sizeof(buf),
                  "%s · %02lld:%02lld",
                  state.active_ ? (state.connecting_ ? "正在呼叫洛天依" : "实时语音通话中") : "语音通话待机",
                  elapsed_seconds / 60,
                  elapsed_seconds % 60);
    ImGui::PushFont(nullptr, theme.metric("font_size_body"));
    const auto tsz = ImGui::CalcTextSize(buf);
    draw->AddText(ImVec2(bounds.minimum.x + pad_x + 18.f, cy - tsz.y * 0.5f),
                  ImGui::GetColorU32(theme.color("ink")),
                  buf);
    ImGui::PopFont();

    const auto reason = state.call_.value("reason", std::string{});
    if (!reason.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(theme.color("warn"), "%s", reason.c_str());
    }
}

void draw_call_subtitle(const UiTheme& theme, const Json& snapshot, const CallState& state, float width_px) {
    std::string subtitle = state.active_ ? "正在聆听你的声音…" : "点击下方「开始通话」即可与洛天依实时语音交流。";
    const auto messages = snapshot.value("messages", Json::array());
    for (auto it = messages.rbegin(); it != messages.rend(); ++it) {
        if (it->value("role", "") == "assistant") {
            const auto text_val = it->value("text", std::string{});
            if (!text_val.empty())
                subtitle = text_val;
            break;
        }
    }
    const float card_w = std::min(780.f, std::max(160.f, width_px));
    const float offset_x = std::max(0.f, (width_px - card_w) * 0.5f);
    if (offset_x > 0.f)
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + offset_x);
    detail::ColorScope bg(ImGuiCol_ChildBg, theme.color("surface"));
    detail::ColorScope brd(ImGuiCol_Border, theme.color("border2"));
    detail::StyleScope rnd(ImGuiStyleVar_ChildRounding, theme.metric("card_rounding"));
    detail::StyleScope pad(ImGuiStyleVar_WindowPadding, ImVec2(20.f, 14.f));
    const bool open = ImGui::BeginChild("##call_subtitle",
                                        ImVec2(card_w, 0.f),
                                        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    detail::EndScope child{detail::EndScope::Child};
    if (open) {
        detail::FontScope font(theme.metric("font_size_subtitle"));
        detail::ColorScope ink(ImGuiCol_Text, theme.color("ink"));
        ImGui::TextWrapped("%s", subtitle.c_str());
    }
}

void draw_call_waveform(const UiTheme& theme, const Json& snapshot, const CallState& state, float width_px) {
    const auto origin_px = ImGui::GetCursorScreenPos();
    const float step_px = theme.metric("item_spacing_x");
    const float bar_width_px = theme.metric("border_width") * 4.f;
    const float height_px = theme.metric("touch_height");
    const float level = detail::playback_level(snapshot);
    const bool speaking = state.active_ && !state.call_.value("muted", false) && level > detail::kAudioLevelThreshold;
    const detail::LevelWaveform waveform{ImVec2(origin_px.x + width_px * 0.5f, origin_px.y),
                                         detail::kCallBarCount,
                                         step_px,
                                         bar_width_px,
                                         height_px,
                                         bar_width_px,
                                         detail::kCallIdleAmplitude,
                                         10,
                                         false};
    detail::draw_level_waveform(theme, waveform, level, speaking);
    ImGui::Dummy(ImVec2(0, height_px));
}

void draw_call_buttons(const UiTheme& theme, const CallState& state, const Bridge& bridge, float width_px) {
    const float gap = std::max(14.f, theme.metric("touch_gap") * 1.5f);
    const float btn_h = theme.metric("touch_height") * 1.45f;
    const float group_w = std::min(620.f, std::max(180.f, width_px));
    const float start_x = ImGui::GetCursorPosX() + std::max(0.f, (width_px - group_w) * 0.5f);
    ImGui::SetCursorPosX(start_x);
    if (!state.active_) {
        detail::ButtonColors colors(theme, "accent", "accent_ink", "accent_hover");
        if (ImGui::Button("开始通话", ImVec2(group_w, btn_h)))
            bridge->submit("call.start", {});
        return;
    }
    const float btn_w = std::max(1.f, (group_w - 2.f * gap) / 3.f);
    const bool muted = state.call_.value("muted", false);
    {
        detail::ButtonColors mute_colors(theme, muted ? "warn_bg" : "surface", muted ? "warn_ink" : "ink", "btn_hover");
        if (ImGui::Button(muted ? "取消静音" : "静音麦克风", ImVec2(btn_w, btn_h)))
            bridge->submit("call.mute", {{"value", !muted}});
    }
    ImGui::SameLine(0.f, gap);
    {
        detail::ButtonColors barge_colors(theme, "surface", "ink", "btn_hover");
        if (ImGui::Button("一键打断", ImVec2(btn_w, btn_h)))
            bridge->submit("call.barge_in", {});
    }
    ImGui::SameLine(0.f, gap);
    {
        detail::ButtonColors hangup_colors(theme, "err", "badge_ink");
        if (ImGui::Button("挂断通话", ImVec2(btn_w, btn_h)))
            bridge->submit("call.hangup", {});
    }
}
} // 匿名命名空间

void register_call(IUiShellService& shell, Bridge bridge) {
    auto plugin = descriptor(bridge, "builtin.call", "语音通话", UiSlot::DockOverlay, 30, {ICallService::kServiceId});
    plugin.icon = "call";
    plugin.hero = true;
    plugin.on_activate = [bridge] {
        const CallState state(bridge->snapshot());
        if (!state.active_)
            bridge->submit("call.start", {});
    };
    auto timer = std::make_shared<CallTimer>();
    plugin.custom_draw = [bridge, timer](const Json& tokens, float width_px, float height_px) {
        const UiTheme theme{bridge->theme(), tokens};
        const auto snapshot = bridge->snapshot();
        const CallState state(snapshot);
        draw_call_status(theme, state, timer->elapsed_seconds(state), width_px);
        ImGui::Dummy(ImVec2(0, std::max(0.f, height_px * 0.36f)));
        draw_call_subtitle(theme, snapshot, state, width_px);
        ImGui::Spacing();
        draw_call_waveform(theme, snapshot, state, width_px);
        ImGui::Spacing();
        draw_call_buttons(theme, state, bridge, width_px);
    };
    shell.register_plugin(std::move(plugin));
}
} // 命名空间 agentluo::ui_shell::builtin
