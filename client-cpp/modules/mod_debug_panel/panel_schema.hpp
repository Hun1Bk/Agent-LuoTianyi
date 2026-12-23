#pragma once
#include <agentluo/contracts/ui_layout.hpp>
#include <agentluo/contracts/ui_plugin.hpp>
#include <agentluo/contracts/ui_shell.hpp>
#include <string>
#include <utility>

namespace {
using namespace agentluo;
inline Json text(std::string value) {
    return {{"type", "text"}, {"text", std::move(value)}};
}
inline Json badge(std::string value, std::string tone = "accent") {
    return {{"type", "badge"}, {"text", std::move(value)}, {"tone", std::move(tone)}};
}
inline Json button(std::string label, std::string action, Json payload = Json::object(), bool primary = false) {
    Json node{{"type", "button"},
              {"label", std::move(label)},
              {"action", std::move(action)},
              {"payload", std::move(payload)}};
    if (primary)
        node["primary"] = true;
    return node;
}
inline Json field(std::string id, std::string label, std::string value = {}, bool secret = false) {
    return {{"id", std::move(id)}, {"label", std::move(label)}, {"value", std::move(value)}, {"secret", secret}};
}
inline Json form(std::string id, std::string label, std::string action, Json fields, Json payload = Json::object()) {
    return {{"type", "kv_form"},
            {"id", std::move(id)},
            {"button", std::move(label)},
            {"action", std::move(action)},
            {"fields", std::move(fields)},
            {"payload", std::move(payload)}};
}
inline Json card(std::string id, std::string title, Json blocks) {
    return {{"type", "card"}, {"id", std::move(id)}, {"title", std::move(title)}, {"blocks", std::move(blocks)}};
}
inline Json toggle(std::string id, std::string label, bool on, std::string action, Json payload = Json::object()) {
    return {{"type", "switch"},
            {"id", std::move(id)},
            {"label", std::move(label)},
            {"on", on},
            {"action", std::move(action)},
            {"payload", std::move(payload)}};
}
Json slider(const char* id, const char* label, double value, double minimum, double maximum) {
    return {{"type", "slider"},
            {"id", id},
            {"label", label},
            {"value", value},
            {"min", minimum},
            {"max", maximum},
            {"action", "settings.layout_field"},
            {"payload", {{"key", id}}}};
}
Json layout_controls(const Json& snapshot, const Json& config) {
    Json layout = Json::array();
    const std::string cur_dock = config.value("dock_position", std::string("left"));
    const std::string cur_side = config.value("drawer_side", std::string("right"));

    Json dock_buttons = Json::array();
    for (const auto& [edge, label] :
         {std::pair{"left", "左侧栏"}, {"bottom", "底部栏"}, {"right", "右侧栏"}, {"top", "顶部栏"}})
        dock_buttons.push_back(button(label, "ui.set_layout", {{"layout", {{"dock_position", edge}}}}, cur_dock == edge));
    layout.push_back({{"type", "section"}, {"text", "导航栏位置"}});
    layout.push_back({{"type", "grid"}, {"id", "dock_pos"}, {"columns", 4}, {"items", dock_buttons}});

    Json side_buttons = Json::array();
    for (const auto& [side, label] : {std::pair{"right", "右侧抽屉"}, {"left", "左侧抽屉"}})
        side_buttons.push_back(button(label, "ui.set_layout", {{"layout", {{"drawer_side", side}}}}, cur_side == side));
    layout.push_back({{"type", "section"}, {"text", "抽屉弹出方向"}});
    layout.push_back({{"type", "grid"}, {"id", "drawer_side"}, {"columns", 2}, {"items", side_buttons}});

    layout.push_back(slider("drawer_width_ratio", "抽屉宽占比", config.value("drawer_width_ratio", .48), .32, .56));
    layout.push_back(slider("stage_scale", "角色缩放", config.value("stage_scale", 1.0), .75, 1.25));
    layout.push_back(slider("stage_offset_x", "角色水平偏移", config.value("stage_offset_x", 0.0), -160, 160));
    layout.push_back(toggle("dodge",
                            "抽屉自动避让角色",
                            config.value("drawer_dodge_stage", true),
                            "settings.layout_field",
                            {{"key", "drawer_dodge_stage"}}));

    Json preset_buttons = Json::array();
    for (const auto& [preset, label] :
         {std::pair{"rail_left", "左侧栏预设"}, {"bottom_dock", "底部栏预设"}, {"zen", "禅意模式"}})
        preset_buttons.push_back(button(label, "ui.apply_preset", {{"preset", preset}}));
    layout.push_back({{"type", "section"}, {"text", "一键布局预设"}});
    layout.push_back({{"type", "grid"}, {"id", "presets"}, {"columns", 3}, {"items", preset_buttons}});

    layout.push_back(
        {{"type", "grid"},
         {"id", "layout_io"},
         {"columns", 2},
         {"items",
          Json::array({button("导出当前摘要", "ui.export_layout"),
                       button("保存布局配置", "ui.save_layout", Json::object(), true)})}});

    // 结构化呈现导出摘要，避免输出原始 JSON 墙
    if (snapshot.contains("layout_export") && snapshot["layout_export"].is_object()) {
        const auto& exp = snapshot["layout_export"];
        const auto exp_layout = exp.value("layout", Json::object());
        const auto plugin_count = exp.contains("plugins") && exp["plugins"].is_object() ? exp["plugins"].size() : 0u;
        layout.push_back(badge("已导出 · 主题 " + exp.value("theme", std::string("light_tianyi")) + " · 导航 " +
                                   exp_layout.value("dock_position", std::string("left")) + " · 插件 " +
                                   std::to_string(plugin_count) + " 项",
                               "ok"));
    }
    return layout;
}
Json plugin_controls(IUiShellService& shell) {
    Json cards = Json::array();
    for (const auto& plugin : shell.list_plugins()) {
        const auto id = plugin.at("plugin_id").get<std::string>();
        const int order = plugin.value("order", 100);
        const bool ready = plugin.value("backend_ready", false);
        const auto slot = plugin.value("slot", std::string{});
        Json controls = Json::array({
            badge(std::string(ready ? "后端运行中 · " : "后端未加载 · ") + slot, ready ? "ok" : "warn"),
        });
        if (plugin.value("allow_hide", true))
            controls.push_back(
                toggle(id, "显示 UI 入口", plugin.value("ui_visible", true), "ui.set_visible", {{"plugin_id", id}}));
        Json order_row = Json::array({
            button("上移", "ui.set_order", {{"plugin_id", id}, {"order", order > -2147483638 ? order - 10 : order}}),
            button("下移", "ui.set_order", {{"plugin_id", id}, {"order", order < 2147483637 ? order + 10 : order}}),
        });
        controls.push_back({{"type", "grid"}, {"id", "ord_" + id}, {"columns", 2}, {"items", std::move(order_row)}});
        if (slot == "hud_left" || slot == "hud_right")
            controls.push_back(button("交换左右 HUD",
                                      "ui.set_slot",
                                      {{"plugin_id", id}, {"slot", slot == "hud_left" ? "hud_right" : "hud_left"}}));
        cards.push_back(card(id, plugin.value("title", id), std::move(controls)));
    }
    return Json::array({Json{{"type", "grid"}, {"id", "plugin_grid"}, {"columns", 2}, {"items", std::move(cards)}}});
}
Json backend_controls(const Json& snapshot) {
    Json backend = Json::array();
    backend.push_back(button("切换存储后端 (SQLite / Memory)", "module.swap_sync"));
    Json mod_cards = Json::array();
    for (const auto& module : snapshot.value("modules", Json::array())) {
        const auto id = module.value("id", std::string{});
        const auto st = module.value("state", std::string{});
        Json actions = Json::array({badge(st, st == "started" ? "ok" : "warn")});
        if (!module.value("render_host", false) && id != "ui_shell" && id != "debug_panel" && id != "kernel" &&
            id != "host") {
            actions.push_back({{"type", "grid"},
                               {"id", "act_" + id},
                               {"columns", 2},
                               {"items",
                                Json::array({button("重载", "module.reload", {{"id", id}}),
                                             button("卸载", "module.unload", {{"id", id}})})}});
        }
        mod_cards.push_back(card(id, id, std::move(actions)));
    }
    if (!mod_cards.empty())
        backend.push_back({{"type", "grid"}, {"id", "mod_grid"}, {"columns", 2}, {"items", std::move(mod_cards)}});
    for (const auto& id : snapshot.value("reloadable_modules", Json::array()))
        backend.push_back(button("加载 " + id.get<std::string>(), "module.load", {{"id", id}}));
    backend.push_back(form(
        "module", "加载模块", "module.load", Json::array({field("id", "模块 ID"), field("path", "模块路径（可选）")})));
    backend.push_back(button("卸载 GUI", "gui.unload"));
    return backend;
}

inline Json panel_schema(
    IUiShellService& shell, bool maintenance, const Json& modules, const Json& exported, const std::string& error) {
    if (!maintenance)
        return Json{{"blocks",
                     Json::array({card(
                         "maint",
                         "内核与布局维护",
                         Json::array({text("模块与布局调试需要解锁当前会话的维护模式。"),
                                      toggle("maint_on", "解锁维护模式", false, "ui.maint", {{"value", true}})}))})}};
    Json snapshot{{"modules", modules}, {"reloadable_modules", Json::array()}};
    if (!exported.is_null())
        snapshot["layout_export"] = exported;
    Json tabs = Json::array({
        Json{{"id", "tab_plugins"}, {"label", "模块化插件"}, {"blocks", plugin_controls(shell)}},
        Json{{"id", "tab_layout"},
             {"label", "布局与预设"},
             {"blocks", layout_controls(snapshot, shell.export_layout_config().at("layout"))}},
        Json{{"id", "tab_backend"}, {"label", "后端模块"}, {"blocks", backend_controls(snapshot)}},
    });
    return Json{{"blocks",
                 Json::array({toggle("maint_off", "锁定维护模式", true, "ui.maint", {{"value", false}}),
                              Json{{"type", "tabs"}, {"id", "kernel_tabs"}, {"tabs", std::move(tabs)}},
                              text(error)})}};
}
}
