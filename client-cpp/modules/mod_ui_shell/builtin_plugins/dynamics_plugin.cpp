/**
 * 依赖动态服务标识与模块内声明式组件，构造紧凑发布卡、工具栏、清爽动态流及评论列表。
 */
#include "builtin_plugins.hpp"
#include <agentluo/contracts/dynamics.hpp>
#include <agentluo/contracts/json.hpp>
#include <agentluo/contracts/ui_layout.hpp>
#include <agentluo/contracts/ui_shell.hpp>
#include <cstdint>
#include <string>
#include <utility>

namespace agentluo::ui_shell::builtin {
void register_dynamics(IUiShellService& shell, Bridge bridge) {
    auto plugin =
        descriptor(bridge, "builtin.dynamics", "动态广场", UiSlot::DockDrawer, 20, {IDynamicsService::kServiceId});
    plugin.icon = "dynamics";
    plugin.badge_provider = [bridge] {
        const auto unread_count = bridge->snapshot().value("unread_count", std::int64_t{});
        return unread_count ? std::to_string(unread_count) : "";
    };
    plugin.on_activate = [bridge] {
        bridge->submit("dynamics.list", {});
        bridge->submit("dynamics.unread", {});
    };
    plugin.schema_provider = [bridge] {
        const auto snapshot = bridge->snapshot();
        const auto page = snapshot.value("dynamics", Json::object());
        const auto unread = snapshot.value("unread_count", std::int64_t{});
        Json blocks = Json::array();

        if (unread > 0) {
            blocks.push_back(Json{{"type", "badge"},
                                  {"text", std::to_string(unread) + " 条未读动态"},
                                  {"tone", "accent"}});
        }

        // 顶部工具栏：刷新与全部已读并排紧凑排列
        blocks.push_back(Json{{"type", "grid"},
                              {"id", "toolbar"},
                              {"columns", 2},
                              {"items", Json::array({button("刷新动态", "dynamics.list"),
                                                     button("全部已读", "dynamics.read")})}});

        // 顶部紧凑发布卡
        blocks.push_back(Json{{"type", "composer"},
                              {"id", "post"},
                              {"label", "分享此刻"},
                              {"placeholder", "想和天依说些什么？"},
                              {"button", "发布动态"},
                              {"action", "dynamics.post"}});

        const auto items = page.value("items", Json::array());
        if (items.empty()) {
            blocks.push_back(card("empty", "暂无动态", Json::array({text("点击「刷新动态」获取最新内容，或写下第一条动态。")})));
        }

        const auto active_comments_id = snapshot.value("comments_id", std::string{});
        const auto comments = snapshot.value("comments", Json::object());
        for (const auto& post : items) {
            const auto id = post.value("id", std::string{});
            const auto author =
                post.value("author", Json("洛天依")).is_string() ? post.value("author", std::string("洛天依")) : "洛天依";
            const auto created = post.value("created_at", std::string{});
            Json post_blocks = Json::array();
            if (!created.empty())
                post_blocks.push_back(Json{{"type", "section"}, {"text", created}});
            post_blocks.push_back(text(post.value("content", "")));
            post_blocks.push_back(button("展开评论", "dynamics.comments", {{"id", id}}));
            // 仅保留自然评论输入框，彻底移除暴露给用户的原始 parent_id 字段
            post_blocks.push_back(form("reply_" + id,
                                       "回复",
                                       "dynamics.reply",
                                       Json::array({field("content", "写下你的评论…")}),
                                       {{"id", id}}));
            blocks.push_back(card("post_" + id, author, std::move(post_blocks)));

            if (!active_comments_id.empty() && active_comments_id == id) {
                Json comment_blocks = Json::array();
                for (const auto& comment : comments.value("items", Json::array())) {
                    const auto c_author = comment.value("author", std::string("评论"));
                    comment_blocks.push_back(text(c_author + "：" + comment.value("content", "")));
                }
                if (!comment_blocks.empty())
                    blocks.push_back(card("comments_" + id, "评论列表", std::move(comment_blocks)));
            }
        }

        if (page.value("has_more", false))
            blocks.push_back(button("加载更多动态", "dynamics.list", {{"cursor", page.value("next_cursor", "")}}));

        if (active_comments_id.empty()) {
            for (const auto& comment : comments.value("items", Json::array()))
                blocks.push_back(card("c_" + comment.value("id", ""), "评论", Json::array({text(comment.value("content", ""))})));
        }
        if (comments.value("has_more", false))
            blocks.push_back(
                button("更多评论",
                       "dynamics.comments",
                       {{"id", active_comments_id}, {"cursor", comments.value("next_cursor", "")}}));
        return Json{{"blocks", blocks}};
    };
    plugin.on_action = [bridge](const std::string& action, Json payload) {
        if (action == "dynamics.post")
            payload["content"] = payload.value("text", "");
        bridge->submit(action, payload);
    };
    shell.register_plugin(std::move(plugin));
}
} // 命名空间 agentluo::ui_shell::builtin
