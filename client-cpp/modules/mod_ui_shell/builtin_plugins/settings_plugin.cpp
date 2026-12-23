/**
 * 依赖业务服务标识与模块内声明式组件，按分组标签清晰呈现外观、缓存、导入导出与端侧 LLM 密钥。
 */
#include "builtin_plugins.hpp"
#include <agentluo/contracts/client_llm.hpp>
#include <agentluo/contracts/data_transfer.hpp>
#include <agentluo/contracts/display.hpp>
#include <agentluo/contracts/json.hpp>
#include <agentluo/contracts/live2d.hpp>
#include <agentluo/contracts/local_ux.hpp>
#include <agentluo/contracts/sync.hpp>
#include <agentluo/contracts/ui_layout.hpp>
#include <agentluo/contracts/ui_shell.hpp>
#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>

namespace agentluo::ui_shell::builtin {
namespace {
Json styled_button(std::string label,
                   std::string action,
                   Json payload = Json::object(),
                   bool primary = false,
                   std::string tone = {}) {
    Json node = button(std::move(label), std::move(action), std::move(payload));
    if (primary)
        node["primary"] = true;
    if (!tone.empty())
        node["tone"] = std::move(tone);
    return node;
}

Json appearance_tab(const Bridge& bridge, const Json& layout, const Json& snapshot) {
    const std::string active_theme = bridge->theme();
    const bool is_dark = (active_theme == "dark_moonlight");
    Json blocks = Json::array();
    blocks.push_back(card(
        "theme_card",
        "主题配色",
        Json::array({Json{{"type", "grid"},
                          {"id", "theme_row"},
                          {"columns", 2},
                          {"items",
                           Json::array({styled_button("日间 · 天依晴空",
                                                      "ui.set_theme",
                                                      {{"theme", "light_tianyi"}},
                                                      !is_dark),
                                        styled_button("夜间 · 夜空深蓝",
                                                      "ui.set_theme",
                                                      {{"theme", "dark_moonlight"}},
                                                      is_dark)})}}})));

    Json light_blocks = Json::array({
        toggle("auto_theme",
               "光感自动切换日夜主题",
               layout.value("auto_theme_from_light_sensor", true),
               "settings.auto_theme"),
        form("threshold",
             "保存光照阈值",
             "settings.light_threshold",
             Json::array({field("lux",
                                "夜间切换阈值 (lux)",
                                std::to_string(static_cast<int>(layout.value("light_sensor_dark_threshold_lux", 80.0))))})),
    });
    if (bridge->has_service(IDisplayHost::kServiceId) || bridge->has_service(ILive2DService::kServiceId)) {
        light_blocks.push_back(
            toggle("transparent", "桌面透明背景（需合成器支持）", snapshot.value("transparent", false), "display.transparent"));
    }
    blocks.push_back(card("light_sensor", "光感与显示模式", std::move(light_blocks)));
    return Json{{"id", "appearance"}, {"label", "外观与光感"}, {"blocks", std::move(blocks)}};
}

Json cache_tab(const Json& snapshot) {
    const auto cache = snapshot.value("cache", Json::object());
    const auto used_mib = cache.value("total_bytes", std::uint64_t{}) / (1024ULL * 1024ULL);
    const auto quota_mib = cache.value("quota_mib", std::uint64_t{512});
    const double percent = quota_mib > 0 ? std::clamp(100.0 * static_cast<double>(used_mib) / static_cast<double>(quota_mib), 0.0, 100.0) : 0.0;

    Json blocks = Json::array();
    blocks.push_back(Json{{"type", "badge"}, {"text", "assistant_tts 永久免淘汰（含配额清理）"}, {"tone", "ok"}});
    blocks.push_back(Json{{"type", "progress_card"},
                          {"id", "cache_usage"},
                          {"title", "SQLite WAL 本地媒体缓存"},
                          {"badge", "已用 " + std::to_string(static_cast<int>(percent)) + "%"},
                          {"value_text", "已用 " + std::to_string(used_mib) + " MiB / 配额 " + std::to_string(quota_mib) + " MiB"},
                          {"percent", percent},
                          {"tone", percent > 85.0 ? "accent" : "ok"},
                          {"actions", Json::array({button("刷新用量", "cache.stats")})}});
    blocks.push_back(form("quota",
                          "保存配额",
                          "cache.quota",
                          Json::array({field("mib", "缓存配额上限 (MiB)", std::to_string(quota_mib))})));
    blocks.push_back(card(
        "cache_cleanup",
        "缓存清理",
        Json::array({Json{{"type", "grid"},
                          {"id", "prune_grid"},
                          {"columns", 2},
                          {"items",
                           Json::array({button("清理图片缓存", "cache.prune", {{"scope", "image"}}),
                                        button("清理用户语音", "cache.prune", {{"scope", "user_audio"}})})}},
                     styled_button("清理全部可淘汰缓存", "cache.prune", {{"scope", "all"}}, false, "danger")})));
    return Json{{"id", "cache"}, {"label", "本地缓存"}, {"blocks", std::move(blocks)}};
}

Json transfer_tab(const Json& snapshot) {
    const auto preview = snapshot.value("import_preview", Json::object());
    Json blocks = Json::array();
    blocks.push_back(card(
        "export_card",
        "导出本地数据",
        Json::array({form("export",
                          "开始导出",
                          "data.export",
                          Json::array({field("scope", "导出范围", "all"),
                                       field("format", "导出格式", "zip"),
                                       field("path", "输出路径")}))})));

    Json import_blocks = Json::array({form("import",
                                           "1. 预览导入内容（上限 1 MiB）",
                                           "data.preview",
                                           Json::array({field("path", "待导入文件路径"),
                                                        field("format", "来源格式", "auto"),
                                                        field("scope", "范围", "all"),
                                                        field("character_id", "角色", "luotianyi")}))});
    // 结构化呈现导入预览摘要，绝不把原始 preview.dump(2) 贴在界面上
    if (preview.is_object() && !preview.empty()) {
        const auto preview_id = preview.value("preview_id", std::string{});
        std::string summary = preview_id.empty() ? "已生成导入预览" : ("预览编号：" + preview_id);
        if (preview.contains("count") && preview["count"].is_number_integer())
            summary += " · 预计条目 " + std::to_string(preview["count"].get<std::int64_t>());
        else if (preview.contains("messages") && preview["messages"].is_number_integer())
            summary += " · 消息 " + std::to_string(preview["messages"].get<std::int64_t>()) + " 条";
        import_blocks.push_back(Json{{"type", "badge"}, {"text", summary}, {"tone", "accent"}});
    }
    import_blocks.push_back(form("commit",
                                 "2. 确认合并导入",
                                 "data.commit",
                                 Json::array({field("preview_id", "预览编号", preview.value("preview_id", ""))})));
    blocks.push_back(card("import_card", "导入数据（安全预览后合并）", std::move(import_blocks)));
    return Json{{"id", "transfer"}, {"label", "导入导出"}, {"blocks", std::move(blocks)}};
}

Json llm_tab() {
    Json blocks = Json::array({
        Json{{"type", "badge"}, {"text", "API 密钥仅驻留内存，绝不落盘"}, {"tone", "ok"}},
        card("llm",
             "客户端直连 LLM 配置",
             Json::array({form("provider",
                               "载入内存密钥",
                               "client_llm.configure",
                               Json::array({field("type_id", "Provider 类型 ID"),
                                            field("base_url", "Provider Base URL"),
                                            field("model", "模型名称"),
                                            field("api_key", "API Key（内存态）", "", true)}))})),
    });
    return Json{{"id", "llm"}, {"label", "端侧 LLM"}, {"blocks", std::move(blocks)}};
}
} // 匿名命名空间

void register_settings(IUiShellService& shell, Bridge bridge) {
    auto plugin = descriptor(bridge, "builtin.settings", "系统设置", UiSlot::DockDrawer, 80);
    plugin.icon = "settings";
    plugin.on_activate = [bridge] {
        if (bridge->has_service(ISyncService::kServiceId) || bridge->has_service(ILocalUxService::kServiceId))
            bridge->submit("cache.stats", {});
    };
    plugin.schema_provider = [bridge] {
        const auto snapshot = bridge->snapshot(), layout = bridge->layout();
        Json tabs = Json::array();
        tabs.push_back(appearance_tab(bridge, layout, snapshot));
        if (bridge->has_service(ISyncService::kServiceId) || bridge->has_service(ILocalUxService::kServiceId))
            tabs.push_back(cache_tab(snapshot));
        if (bridge->has_service(IDataTransferService::kServiceId))
            tabs.push_back(transfer_tab(snapshot));
        if (bridge->has_service(IClientLlmService::kServiceId))
            tabs.push_back(llm_tab());

        Json blocks = Json::array({Json{{"type", "tabs"}, {"id", "settings_tabs"}, {"tabs", std::move(tabs)}}});
        if (const auto err = snapshot.value("last_error", std::string{}); !err.empty())
            blocks.push_back(Json{{"type", "badge"}, {"text", err}, {"tone", "err"}});
        return Json{{"blocks", std::move(blocks)}};
    };
    shell.register_plugin(std::move(plugin));
}
} // 命名空间 agentluo::ui_shell::builtin
