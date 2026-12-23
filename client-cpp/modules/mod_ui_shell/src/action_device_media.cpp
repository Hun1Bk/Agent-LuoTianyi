#include "ui_controller.hpp"
#include <agentluo/contracts/audio_replay.hpp>
#include <agentluo/contracts/call.hpp>
#include <agentluo/contracts/client_llm.hpp>
#include <agentluo/contracts/data_transfer.hpp>
#include <agentluo/contracts/local_ux.hpp>
#include <agentluo/contracts/pairing.hpp>
#include <agentluo/contracts/sync.hpp>
#include <filesystem>
#include <fstream>

namespace agentluo::ui_shell {
Json UiShellController::pairing_action(const std::string& action, const Json& payload) {
    auto pairing = require<IPairingService>();
    if (action == "pairing.status")
        return pairing->status();
    if (action == "pairing.pair") {
        if (!payload.is_object() || !payload.contains("code") || !payload["code"].is_string() ||
            (payload.contains("token") && !payload["token"].is_string()))
            throw std::invalid_argument("pairing requires string code and optional string token");
        return await(pairing->pair(payload["code"].get<std::string>(), payload.value("token", std::string{})));
    }
    throw std::invalid_argument("unknown pairing action");
}
Json UiShellController::cache_action(const std::string& action, const Json& payload) {
    auto sync = services_.find<ISyncService>();
    auto local_ux = services_.find<ILocalUxService>();
    if (!sync && !local_ux)
        throw std::runtime_error("cache backend not loaded");
    if (action == "cache.quota") {
        const auto quota_mib = payload.at("mib").is_string() ? std::stoull(payload.at("mib").get<std::string>())
                                                             : payload.at("mib").get<std::uint64_t>();
        await(local_ux ? local_ux->set_cache_quota_mib(quota_mib) : sync->set_cache_quota_mib(quota_mib));
    } else if (action == "cache.prune")
        await(local_ux ? local_ux->prune_cache(payload.value("scope", "all"))
                       : sync->prune_cache(payload.value("scope", "all")));
    else if (action != "cache.stats")
        throw std::invalid_argument("unknown cache action");
    const auto stats = await(local_ux ? local_ux->cache_stats() : sync->cache_stats());
    Json result{{"total_bytes", stats.total_bytes},
                {"quota_mib", stats.quota_mib},
                {"assistant_tts_bytes", stats.assistant_tts.bytes},
                {"assistant_tts_protected", true}};
    update([&](Json& snapshot) {
        snapshot["cache"] = result;
    });
    return result;
}
Json UiShellController::data_action(const std::string& action, const Json& payload) {
    auto transfer = require<IDataTransferService>();
    auto path = payload.value("path", std::string{});
    if (!path.empty() && std::filesystem::path(path).is_relative()) {
        if (paths_.data_dir.empty())
            throw std::runtime_error("data_dir required for relative transfer paths");
        path = (std::filesystem::path(paths_.data_dir) / path).string();
    }
    if (action == "data.export")
        await(transfer->export_data(payload.value("scope", "all"), payload.value("format", "zip"), path));
    else if (action == "data.preview") {
        const auto format = payload.value("format", std::string("auto"));
        const auto import_scope = payload.value("scope", std::string("all"));
        const auto character_id = payload.value("character_id", std::string("luotianyi"));
        if (format.size() > 32 || import_scope.size() > 16 || character_id.size() > 256)
            throw std::length_error("GUI import parameters exceed byte budget");
        if (!std::filesystem::is_regular_file(path))
            throw std::runtime_error("import path must be a regular file");
        std::ifstream input(path, std::ios::binary | std::ios::ate);
        if (!input)
            throw std::runtime_error("cannot open import file");
        const auto size = input.tellg();
        if (size <= 0 || size > static_cast<std::streamoff>(ui_shell::kMaxUiImportBytes))
            throw std::length_error("GUI import file must be 1 byte..1 MiB");
        std::vector<std::byte> bytes(static_cast<std::size_t>(size));
        input.seekg(0);
        if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
            throw std::runtime_error("cannot read import file");
        if (input.peek() != std::char_traits<char>::eof())
            throw std::length_error("import file grew during read");
        auto preview = await(transfer->preview_import(format, import_scope, character_id, std::move(bytes)));
        Json result{{"preview_id", preview.preview_id}, {"counts", preview.counts}, {"warnings", preview.warnings}};
        update([&](Json& snapshot) {
            snapshot["import_preview"] = result;
        });
        return result;
    } else if (action == "data.commit")
        return await(transfer->commit_import(payload.at("preview_id").get<std::string>(), "merge", false, false));
    else
        throw std::invalid_argument("unknown data action");
    return {{"ok", true}};
}
Json UiShellController::call_action(const std::string& action, const Json& payload) {
    auto call = require<ICallService>();
    if (action == "call.mute" || action == "call.barge_in") {
        events_.publish(CallControlEvent{action == "call.mute" ? "mute" : "barge_in", payload.value("value", false)});
        return {{"queued", true}};
    }
    if (action == "call.capability") {
        auto result = await(call->check_capability(payload.value("character_id", "luotianyi")));
        update([&](Json& snapshot) {
            snapshot["capability"] = result;
        });
        return result;
    }
    if (action == "call.start")
        call->start_call(payload.value("character_id", "luotianyi"));
    else if (action == "call.hangup")
        call->hangup();
    else
        throw std::invalid_argument("unknown call action");
    return {{"queued", true}};
}
Json UiShellController::replay_action(const std::string& action) {
    auto replay = require<IAudioReplayService>();
    if (action == "replay.pause")
        replay->pause();
    else if (action == "replay.resume")
        replay->resume();
    else if (action == "replay.stop")
        replay->stop();
    else
        throw std::invalid_argument("unknown replay action");
    return {{"ok", true}};
}
Json UiShellController::play_message_action(const std::string& action, const Json& payload) {

    auto replay = require<IAudioReplayService>();
    await(replay->play_message_audio(payload.at("uuid").get<std::string>(),
                                     action == "chat.play_tts" ? "assistant_tts" : "user_audio"));
    return {{"ok", true}};
}
Json UiShellController::configure_client_llm(const Json& payload) {

    auto client_llm = require<IClientLlmService>();
    client_llm->configure_provider(payload.at("type_id").get<std::string>(),
                                   {payload.value("base_url", ""),
                                    payload.value("api_key", ""),
                                    payload.value("model", ""),
                                    payload.value("stream", true)});
    return {{"ok", true}};
}
} // namespace agentluo::ui_shell
