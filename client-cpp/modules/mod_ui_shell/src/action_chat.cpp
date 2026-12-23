#include "ui_controller.hpp"
#include <agentluo/contracts/audio.hpp>
#include <agentluo/contracts/base.hpp>
#include <agentluo/contracts/call.hpp>
#include <agentluo/contracts/chat.hpp>
#include <agentluo/contracts/tracked_media.hpp>
#include <agentluo/contracts/dynamics.hpp>
#include <agentluo/contracts/local_ux.hpp>
#include <agentluo/contracts/sync.hpp>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>

namespace agentluo::ui_shell {
std::string local_message_id() {
    static std::atomic<std::uint64_t> sequence{};
    const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
    return "gui-" + std::to_string(stamp) + "-" + std::to_string(++sequence);
}
std::vector<std::byte> test_voice() {
    std::vector<std::byte> pcm_bytes(16000 * 2);
    for (std::size_t i = 0; i < 16000; ++i) {
        const auto value = static_cast<std::int16_t>(std::sin(i * 2.0 * 3.141592653589793 * 440 / 16000) * 6000);
        pcm_bytes[i * 2] = std::byte(static_cast<unsigned>(value) & 255);
        pcm_bytes[i * 2 + 1] = std::byte((static_cast<unsigned>(value) >> 8) & 255);
    }
    return pcm_bytes;
}
template <class Callback>
Json UiShellController::send_chat(const std::string& type,
                                  const std::string& text,
                                  const std::string& retry,
                                  Callback callback, bool tracked) {
    ChatMessageItem local;
    local.uuid = local.client_msg_id = local_message_id();
    local.role = "user";
    local.type = type;
    local.text = text;
    local.timestamp = std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
    local.delivery_state = "sending";
    if (tracked) {
        update([&](Json&) {
            if (!retry.empty()) {
                local.client_msg_id = state_->chat_.retry(retry, text);
                local.uuid = retry;
            } else
                state_->chat_.merge(local);
        });
    }
    const auto complete = [&](const std::string& status, const std::string& error = {}) {
        if (tracked)
            update([&](Json&) { state_->chat_.complete(local.client_msg_id, status, error); });
    };

    try {
        auto future = callback(local.client_msg_id);
        auto result = await(std::move(future));
        if (result.is_object() && ((result.contains("ok") && result["ok"] == false) ||
                                   (result.contains("success") && result["success"] == false)))
            throw std::runtime_error("message send rejected");
        complete("sent");
        return result;
    } catch (const ProtocolError& error) {
        complete("failed", "message send rejected (HTTP " + std::to_string(error.status) + ")");
        throw;
    } catch (const std::exception& error) {
        complete("failed", error.what());
        throw;
    } catch (...) {
        complete("failed", "unknown message send error");
        throw;
    }
}
Json UiShellController::send_image(const Json& payload) {
    std::shared_ptr<IChatService> chat;
    std::vector<std::byte> bytes;
    std::string mime_type;
    std::exception_ptr preparation_error;
    try {
        chat = require<IChatService>();
        const std::filesystem::path path = payload.at("path").get<std::string>();
        auto extension = path.extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
        const std::map<std::string, std::string> mime_types{{".png", "image/png"},
                                                            {".jpg", "image/jpeg"},
                                                            {".jpeg", "image/jpeg"},
                                                            {".gif", "image/gif"},
                                                            {".webp", "image/webp"}};
        if (!mime_types.contains(extension))
            throw std::invalid_argument("supported images: png, jpg, jpeg, gif, webp");
        std::ifstream input(path, std::ios::binary | std::ios::ate);
        if (!input)
            throw std::runtime_error("cannot open image");
        const auto size = input.tellg();
        if (size <= 0 || size > 6 * 1024 * 1024)
            throw std::length_error("image must be 1 byte..6 MiB");
        bytes.resize(static_cast<std::size_t>(size));
        input.seekg(0);
        if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
            throw std::runtime_error("cannot read image");
        mime_type = mime_types.at(extension);
    } catch (...) {
        preparation_error = std::current_exception();
    }
    auto* tracked = dynamic_cast<ITrackedMediaSender*>(chat.get());
    // 本地准备失败由 UI 记录，旧服务提交后的消息仍完全由事件维护。
    return send_chat("image", "", {}, [&](const auto& id) {
        if (preparation_error)
            std::rethrow_exception(preparation_error);
        if (tracked)
            return tracked->send_image_with_id(std::move(bytes), mime_type, id);
        return chat->send_image(std::move(bytes), mime_type);
    }, preparation_error || tracked != nullptr);
}
Json UiShellController::chat_send_action(const std::string& action, const Json& payload) {
    if (action == "chat.send_text") {
        const auto text = payload.value("text", std::string{});
        return send_chat("text", text, payload.value("retry_of", std::string{}), [&](const auto& id) {
            return require<IChatService>()->send_text(text, id);
        });
    }
    if (action == "chat.send_image") {
        return send_image(payload);
    }
    if (action == "chat.send_recording") {
        std::shared_ptr<IChatService> chat;
        std::vector<std::byte> pcm_bytes;
        std::exception_ptr preparation_error;
        try {
            chat = require<IChatService>();
            auto audio = require<IAudioService>();
            if (recording_id_ != reinterpret_cast<std::uintptr_t>(audio.get()) ||
                recording_generation_ != snapshot().value("audio_generation", std::uint64_t{})) {
                recording_id_ = 0;
                update([](Json& snapshot) {
                    snapshot["recording"] = false;
                });
                throw std::runtime_error("recording audio was unloaded or replaced");
            }
            pcm_bytes = audio->stop_recording();
            recording_id_ = 0;
            update([](Json& snapshot) {
                snapshot["recording"] = false;
            });
        } catch (...) {
            preparation_error = std::current_exception();
        }
        auto* tracked = dynamic_cast<ITrackedMediaSender*>(chat.get());
        return send_chat("voice", "", {}, [&](const auto& id) {
            if (preparation_error)
                std::rethrow_exception(preparation_error);
            if (tracked)
                return tracked->send_voice_pcm_with_id(std::move(pcm_bytes), 16000, id);
            return chat->send_voice_pcm(std::move(pcm_bytes), 16000);
        }, preparation_error || tracked != nullptr);
    }
    if (action == "chat.test_voice" || action == "call.inject_voice") {
        auto audio = require<IAudioService>();
        if (audio->backend() != "virtual")
            throw std::runtime_error("test voice requires virtual audio");
        auto pcm_bytes = test_voice();
        if (action == "call.inject_voice") {
            auto call = require<ICallService>();
            if (call->state().status != CallState::Active)
                throw std::runtime_error("call is not active");
            audio->inject_input_pcm(pcm_bytes, 16000);
            return {{"injected_bytes", pcm_bytes.size()}};
        }
        auto chat = require<IChatService>();
        return await(chat->send_voice_pcm(std::move(pcm_bytes), 16000));
    }
    throw std::invalid_argument("unknown chat send action");
}
Json UiShellController::history_action(const Json& payload) {
    auto sync = require<ISyncService>();
    HistoryPage page;
    const bool offline = payload.value("local_only", false);
    if (!offline) {
        await(sync->synchronize());
        std::optional<std::int64_t> through;
        if (payload.contains("through_index"))
            through = payload.at("through_index").get<std::int64_t>();
        page = await(sync->fetch_page(through, 50));
    } else {
        // 本地历史由显式 GUI 动作选择；远端认证和协议错误绝不被回退吞掉。
        const auto through = payload.value("through_index", std::numeric_limits<std::int64_t>::max());
        if (through < 0)
            throw std::invalid_argument("negative through_index");
        const auto before = through == std::numeric_limits<std::int64_t>::max() ? 0 : through + 1;
        page.items = await(sync->cached_history(before, 51));
        std::sort(page.items.begin(), page.items.end(), [](const auto& left, const auto& right) {
            return left.chat_index < right.chat_index;
        });
        page.has_more = page.items.size() > 50;
        if (page.has_more)
            page.items.erase(page.items.begin());
        page.covered_range = {{"through_index", through}, {"complete", false}};
    }
    if (page.items.size() > 50)
        throw std::length_error("GUI history page exceeds message budget");
    for (const auto& item : page.items)
        ui_shell::ChatWindow::validate(item);
    std::sort(page.items.begin(), page.items.end(), [](const auto& left, const auto& right) {
        return left.chat_index < right.chat_index;
    });
    (void)ui_shell::json_memory_cost(page.covered_range, 4096);
    Json result;
    update([&](Json& snapshot) {
        const auto first = state_->chat_.first_committed();
        const bool older = payload.contains("through_index") && !page.items.empty() && first > 0 &&
                           page.items.front().chat_index < first;
        Json cursors = Json::array();
        for (const auto& item : page.items)
            cursors.push_back({{"index", item.chat_index}});
        // 反向合并旧页，逐条释放提供方正文；窗口只保留请求方向上的有界部分。
        for (std::size_t n = 0; n < page.items.size(); ++n) {
            const auto index = older ? page.items.size() - n - 1 : n;
            state_->chat_.merge(page.items[index], older);
            page.items[index] = ChatMessageItem{};
        }
        Json history{{"items", std::move(cursors)},
                     {"has_more", page.has_more},
                     {"covered_range", std::move(page.covered_range)},
                     {"offline", offline}};
        (void)ui_shell::json_memory_cost(history, ui_shell::ChatWindow::kHistoryBytes);
        snapshot["history"] = std::move(history);
        result = snapshot["history"];
    });
    return result;
}
Json UiShellController::quick_prompts_action() {

    auto local_ux = require<ILocalUxService>();
    const auto prompts = await(local_ux->list_quick_prompts());
    update([&](Json& snapshot) {
        snapshot["quick_prompts"] = prompts;
    });
    return prompts;
}
Json UiShellController::record_audio_action() {

    auto audio = require<IAudioService>();
    if (recording_id_ && recording_generation_ == snapshot().value("audio_generation", std::uint64_t{}))
        throw std::runtime_error("debug recording already active");
    audio->start_recording(16000);
    recording_id_ = reinterpret_cast<std::uintptr_t>(audio.get());
    recording_generation_ = snapshot().value("audio_generation", std::uint64_t{});
    update([](Json& snapshot) {
        snapshot["recording"] = true;
    });
    return {{"recording", true}};
}
Json UiShellController::dynamics_action(const std::string& action, const Json& payload) {
    auto dynamics = require<IDynamicsService>();
    if (action == "dynamics.list" || action == "dynamics.comments") {
        auto page =
            action == "dynamics.list"
                ? await(dynamics->list_dynamics(20, payload.value("cursor", "")))
                : await(dynamics->list_comments(payload.at("id").get<std::string>(), 20, payload.value("cursor", "")));
        update([&](Json& snapshot) {
            snapshot[action == "dynamics.list" ? "dynamics" : "comments"] = page;
            if (action == "dynamics.comments")
                snapshot["comments_id"] = payload.at("id");
        });
        return page;
    }
    if (action == "dynamics.post") {
        const auto iterator = await(dynamics->create_dynamic(payload.value("content", "")));
        return {{"id", iterator.id}, {"content", iterator.content}};
    }
    if (action == "dynamics.reply") {
        const auto character = await(dynamics->create_comment(
            payload.at("id").get<std::string>(), payload.value("content", ""), payload.value("parent_id", "")));
        return {{"id", character.id}, {"content", character.content}};
    }
    if (action == "dynamics.read")
        await(dynamics->mark_read());
    else if (action != "dynamics.unread")
        throw std::invalid_argument("unknown dynamics action");
    const auto unread = await(dynamics->get_unread());
    update([&](Json& snapshot) {
        snapshot["unread"] = unread.has_unread;
        snapshot["unread_count"] = unread.unread_count;
    });
    return {{"has_unread", unread.has_unread}, {"unread_count", unread.unread_count}};
}
} // namespace agentluo::ui_shell
