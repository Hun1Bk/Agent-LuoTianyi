/**
 * 依赖认证服务快照、配对状态与 ImGui 作用域，分标签绘制手机扫码配对、账号密码登录与协议确认。
 */
#include "builtin_plugins.hpp"
#include <agentluo/contracts/auth.hpp>
#include <agentluo/contracts/json.hpp>
#include <agentluo/contracts/ui_layout.hpp>
#include <agentluo/contracts/ui_shell.hpp>
#include <algorithm>
#include <array>
#include <string>
#include <ui_shell/draw_components.hpp>
#include <ui_shell/imgui_scope.hpp>
#include <utility>

namespace agentluo::ui_shell::builtin {
namespace {
struct AuthForm {
    std::array<char, 512> server_{};
    std::array<char, 128> user_{}, password_{}, invite_{};
    int active_tab_{-1}; // -1 = 自动选择（配对就绪优先扫码，否则账号登录）；0 = 扫码配对，1 = 账号登录
};

void draw_agreement(const Bridge& bridge, const UiTheme& theme, const Json& snapshot) {
    const float touch = theme.metric("touch_height");
    const auto agreement = snapshot.value("agreement", Json::object());
    ImGui::TextWrapped("403 · 协议确认 · %s", agreement.value("version", "").c_str());
    {
        detail::ColorScope bg(ImGuiCol_ChildBg, theme.color("subtle"));
        detail::ColorScope brd(ImGuiCol_Border, theme.color("border2"));
        const bool open =
            ImGui::BeginChild("agreement",
                              ImVec2(0, ImGui::GetContentRegionAvail().y * theme.metric("agreement_height_ratio")),
                              ImGuiChildFlags_Borders);
        detail::EndScope scope{detail::EndScope::Child};
        if (open)
            ImGui::TextWrapped("%s", agreement.value("content", "").c_str());
    }
    {
        detail::ButtonColors primary(theme, "accent", "accent_ink", "accent_hover");
        if (ImGui::Button("同意并重试", ImVec2(-1, touch)))
            bridge->submit("auth.accept", {});
    }
    detail::ColorScope hint_color(ImGuiCol_Text, theme.color("muted"));
    ImGui::TextWrapped("同意后继续原登录或注册请求。协议更新时会重新展示，可关闭弹窗稍后处理。");
}

void draw_segmented_tabs(const UiTheme& theme, int& active_tab) {
    const float width = ImGui::GetContentRegionAvail().x;
    const float gap = theme.metric("touch_gap");
    const float tab_w = std::max(80.f, (width - gap) * 0.5f);
    const float tab_h = theme.metric("touch_height");
    constexpr std::array<const char*, 2> kLabels{"手机扫码配对（推荐）", "账号密码登录"};
    for (int idx = 0; idx < 2; ++idx) {
        if (idx > 0)
            ImGui::SameLine(0.f, gap);
        const bool selected = (active_tab == idx);
        detail::ColorScope bg(ImGuiCol_Button, theme.color(selected ? "accent_soft" : "subtle"));
        detail::ColorScope hover(ImGuiCol_ButtonHovered, theme.color(selected ? "accent_tint" : "btn_hover"));
        detail::ColorScope brd(ImGuiCol_Border, theme.color(selected ? "accent" : "border"));
        detail::ColorScope fg(ImGuiCol_Text, theme.color(selected ? "accent_deep" : "ink2"));
        detail::StyleScope brd_sz(ImGuiStyleVar_FrameBorderSize, std::max(1.f, theme.metric("border_width")));
        if (ImGui::Button(kLabels[idx], ImVec2(tab_w, tab_h)))
            active_tab = idx;
    }
    ImGui::Spacing();
}

void draw_pairing_tab(const Bridge& bridge, const UiTheme& theme, const Json& snapshot) {
    const auto pairing = snapshot.value("pairing", Json::object());
    detail::draw_pairing_card(theme, pairing, false);
    ImGui::Spacing();
    const float touch = theme.metric("touch_height");
    {
        detail::ButtonColors primary(theme, "accent", "accent_ink", "accent_hover");
        if (ImGui::Button("刷新配对码", ImVec2(160.f, touch)))
            bridge->submit("pairing.refresh", {});
    }
    if (const auto error = snapshot.value("last_error", ""); !error.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(theme.color("err"), "%s", error.c_str());
    }
}

void draw_credentials(const Bridge& bridge,
                      const UiTheme& theme,
                      const Json& snapshot,
                      const std::shared_ptr<AuthForm>& form_state) {
    const float touch = theme.metric("touch_height");
    const float width = ImGui::GetContentRegionAvail().x;
    const float gap = theme.metric("touch_gap");
    const float pad_y = std::max(theme.metric("frame_padding_y"), (touch - ImGui::GetTextLineHeight()) * 0.5f);

    const auto input = [&](const char* label, const char* id, auto& buffer, float field_w,
                           const char* hint, ImGuiInputTextFlags flags = 0) {
        ImGui::BeginGroup();
        {
            detail::FontScope lbl_font(theme.metric("font_size_aux"));
            detail::ColorScope lbl_color(ImGuiCol_Text, theme.color("ink2"));
            ImGui::TextUnformatted(label);
        }
        ImGui::SetNextItemWidth(field_w);
        detail::ColorScope fbg(ImGuiCol_FrameBg, theme.color("field_bg"));
        detail::ColorScope fbrd(ImGuiCol_Border, theme.color("border2"));
        detail::StyleScope fbrd_sz(ImGuiStyleVar_FrameBorderSize, std::max(1.f, theme.metric("border_width")));
        detail::StyleScope fpad(ImGuiStyleVar_FramePadding, ImVec2(theme.metric("frame_padding_x"), pad_y));
        ImGui::InputTextWithHint(id, hint, buffer.data(), buffer.size(), flags);
        ImGui::EndGroup();
    };

    const bool two_columns = width >= 360.f;
    const float half_w = two_columns ? (width - gap) * 0.5f : width;

    input("服务器地址", "##server", form_state->server_, width, "https://api.example.com");
    input("用户名", "##username", form_state->user_, half_w, "请输入用户名");
    if (two_columns)
        ImGui::SameLine(0.f, gap);
    input("密码", "##password", form_state->password_, half_w, "请输入密码", ImGuiInputTextFlags_Password);
    input("邀请码（仅注册或重置密码时填写）", "##invite", form_state->invite_, width, "可选");

    const Json payload{{"server_url", form_state->server_.data()},
                       {"username", form_state->user_.data()},
                       {"password", form_state->password_.data()},
                       {"invite_code", form_state->invite_.data()}};

    ImGui::Spacing();
    // 高对比度天依蓝 Primary 主按钮（保留 ImGui ID "登录" 以兼容现有回归测试）
    {
        detail::ButtonColors primary(theme, "accent", "accent_ink", "accent_hover");
        if (ImGui::Button("立即登录###登录", ImVec2(width, touch))) {
            bridge->submit("auth.login", payload);
            form_state->password_.fill(0);
        }
    }
    // 次要操作行：清晰弱化对比，告别四个同色浅灰按钮
    constexpr std::array secondary{std::pair{"自动登录", "auth.auto_login"},
                                   std::pair{"注册账号", "auth.register"},
                                   std::pair{"重置密码", "auth.reset"}};
    const float sec_w = std::max(touch, (width - 2.f * gap) / 3.f);
    for (std::size_t i = 0; i < secondary.size(); ++i) {
        if (i > 0)
            ImGui::SameLine(0.f, gap);
        detail::ColorScope sbg(ImGuiCol_Button, theme.color("subtle"));
        detail::ColorScope shv(ImGuiCol_ButtonHovered, theme.color("btn_hover"));
        detail::ColorScope sfg(ImGuiCol_Text, theme.color("ink2"));
        if (ImGui::Button(secondary[i].first, ImVec2(sec_w, touch))) {
            bridge->submit(secondary[i].second, payload);
            form_state->password_.fill(0);
        }
    }
    if (const auto error = snapshot.value("last_error", ""); !error.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(theme.color("err"), "%s", error.c_str());
    }
}
} // 匿名命名空间

void register_auth(IUiShellService& shell, Bridge bridge) {
    auto form_state = std::make_shared<AuthForm>();
    const auto server = bridge->snapshot().value("server_url", std::string{});
    std::copy_n(server.data(), std::min(server.size(), form_state->server_.size() - 1), form_state->server_.data());
    auto plugin = descriptor(bridge, "builtin.auth", "设备配对与账号登录", UiSlot::Modal, 10, {IAuthService::kServiceId});
    plugin.default_visible = false;
    plugin.custom_draw = [bridge, form_state](const Json& tokens, float, float) {
        const UiTheme theme{bridge->theme(), tokens};
        const auto snapshot = bridge->snapshot();
        if (snapshot.value("agreement_required", false)) {
            draw_agreement(bridge, theme, snapshot);
            return;
        }
        const auto pairing = snapshot.value("pairing", Json::object());
        const bool pairing_ready =
            !pairing.value("url", std::string{}).empty() && !pairing.value("code", std::string{}).empty();
        if (form_state->active_tab_ < 0)
            form_state->active_tab_ = (!logged_in(snapshot) && pairing_ready) ? 0 : 1;

        draw_segmented_tabs(theme, form_state->active_tab_);
        if (form_state->active_tab_ == 0)
            draw_pairing_tab(bridge, theme, snapshot);
        else
            draw_credentials(bridge, theme, snapshot, form_state);
    };
    shell.register_plugin(std::move(plugin));
}
} // 命名空间 agentluo::ui_shell::builtin
