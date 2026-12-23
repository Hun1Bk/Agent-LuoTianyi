#include "delivery_outbox.hpp"
namespace agentluo::chat::detail {
using namespace std::chrono_literals;
Json DeliveryOutbox::outgoing_frame(const Json& frame) {
    auto outgoing = frame;
    if (outgoing.value("type", "") == "user_text" || outgoing.value("type", "") == "user_image") {
        // 空类型列表显式清除服务端保留的上次连接能力声明。
        outgoing["payload"]["llm_mode"] = {{"types", Json::array()}, {"stream", true}};
        if (auto llm = context_.services_.find<IClientLlmService>()) {
            auto types = llm->enabled_types();
            if (!types.empty())
                outgoing["payload"]["llm_mode"] = {{"types", types}, {"stream", true}};
        }
    }
    return outgoing;
}
void DeliveryOutbox::prepare_transaction(Json& frame,
                                         const std::string& id,
                                         Clock::time_point& deadline,
                                         const auth_session::Snapshot& snapshot) {

    const auto created = frame.at("client_created_at_ms").get<std::int64_t>();
    const auto age = std::max<std::int64_t>(0, wire::now_ms() - created);
    deadline = std::min(
        deadline,
        Clock::now() +
            std::chrono::milliseconds(std::max<std::int64_t>(
                0, std::chrono::duration_cast<std::chrono::milliseconds>(wire::kMessageLifetime).count() - age)));
    context_.validate(snapshot);
    if (frame.at("payload").value("history_epoch", std::string{}).empty()) {
        context_.update_epoch(context_.sync_for(snapshot,
                                                [&] {
                                                    return context_.sync_->synchronize();
                                                }),
                              snapshot);
        frame["payload"]["history_epoch"] = context_.epoch();
    }
    auto stored = frame;
    stored["_auth_owner"] = {{"server", snapshot.server}, {"user", snapshot.tokens.user_id}};
    context_.sync_for(snapshot, [&] {
        return context_.sync_->put_pending(
            {id, frame.at("payload").value("history_epoch", context_.epoch()), stored, nullptr});
    });
}

// One registration spans readiness, transmit, ACK timeout and backoff. All waits
// use the same predicate lock as the final pre-send check in send_for().
std::optional<Json> DeliveryOutbox::await_reply(AckRegistration& ack,
                                                const auth_session::Snapshot& snapshot,
                                                Clock::time_point until,
                                                WaitPhase phase,
                                                std::optional<std::uint64_t> recovery_generation) {
    std::unique_lock lock(context_.mutex_);
    context_.wait_identity(lock, until, [&] {
        const bool ready = context_.ready_ && context_.authenticated_ && context_.connection_snapshot_ &&
                           context_.connection_snapshot_->generation == snapshot.generation;
        return context_.stopped_ || context_.fatal_ || !context_.is_current_identity(snapshot) ||
               (recovery_generation && (!context_.active_socket(*recovery_generation) ||
                                        context_.socket_generation_ != *recovery_generation)) ||
               ack.ready() ||
               (phase == WaitPhase::Connection && ready) || (phase == WaitPhase::Receipt && !ready);
    });
    if (context_.stopped_ || context_.fatal_)
        throw std::runtime_error("chat stopped or authentication failed");
    if (!context_.is_current_identity(snapshot))
        throw std::runtime_error("authentication identity changed");
    if (recovery_generation && (!context_.active_socket(*recovery_generation) ||
                                context_.socket_generation_ != *recovery_generation))
        throw std::runtime_error("chat connection changed during recovery");
    return ack.take();
}
Json DeliveryOutbox::send_durable_request(Json frame,
                                          Clock::time_point deadline,
                                          const auth_session::Snapshot& snapshot,
                                          std::optional<std::uint64_t> recovery_generation) {
    const auto id = frame.at("client_msg_id").get<std::string>();
    prepare_transaction(frame, id, deadline, snapshot);
    AckRegistration ack(context_.acknowledgements_, context_.mutex_, id, snapshot.generation);
    std::optional<Json> reply;
    for (int attempt = 0; attempt <= wire::kRetryCount; ++attempt) {
        if (recovery_generation) {
            std::lock_guard lock(context_.mutex_);
            if (context_.socket_generation_ != *recovery_generation ||
                !context_.active_socket(*recovery_generation))
                throw std::runtime_error("chat connection changed during recovery");
        }
        if (!reply)
            reply = await_reply(ack, snapshot, deadline, WaitPhase::Connection, recovery_generation);
        if (!reply && Clock::now() < deadline) {
            auto outgoing = outgoing_frame(frame);
            const bool sent = context_.send_for(outgoing, snapshot, &ack, deadline);
            auto until = sent ? Clock::now() + std::chrono::milliseconds(ack_timeout_ms_) : Clock::now();
            reply = await_reply(ack, snapshot, std::min(until, deadline), WaitPhase::Receipt, recovery_generation);
        }
        if (reply && reply->value("ok", false)) {
            context_.sync_for(snapshot, [&] {
                return context_.sync_->confirm_pending(id, *reply);
            });
            return std::move(*reply);
        }
        if (reply && !reply->value("retryable", false)) {
            context_.sync_for(snapshot, [&] {
                return context_.sync_->remove_pending(id);
            });
            context_.alert("CHAT_NACK", reply->dump());
            throw ProtocolError(400, *reply);
        }
        if (attempt == wire::kRetryCount || Clock::now() >= deadline)
            break;
        const auto backoff = Clock::now() + std::chrono::seconds(std::min(2 << attempt, 30));
        reply = await_reply(ack, snapshot, std::min(deadline, backoff), WaitPhase::Backoff, recovery_generation);
    }
    context_.sync_for(snapshot, [&] {
        return context_.sync_->remove_pending(id);
    });
    context_.alert("CHAT_RETRY_EXHAUSTED", id);
    throw std::runtime_error("message retry/240s lifetime exhausted");
}
void DeliveryOutbox::publish_delivery_state(ChatMessageItem message,
                                            const std::string& status,
                                            const std::string& error) {
    message.delivery_state = status;
    if (!error.empty())
        message.data["error"] = error;
    context_.events_.publish(ChatMessageReceivedEvent{std::move(message), status != "sending"});
}
ChatMessageItem
DeliveryOutbox::outgoing_message(const std::string& id, const std::string& type, const std::string& text) {
    ChatMessageItem message;
    message.uuid = message.client_msg_id = id;
    message.role = "user";
    message.type = type;
    message.text = text;
    message.timestamp = static_cast<double>(wire::now_ms()) / 1000.0;
    return message;
}
std::future<Json> DeliveryOutbox::enqueue(std::string type, Json payload, std::string id) {
    const auto snapshot = auth_session::capture(*context_.auth_, context_.session_);
    auto request_frame = wire::frame(std::move(type), std::move(payload), std::move(id));
    const auto kind = request_frame.value("type", std::string{});
    const bool visible = kind == "user_text" || kind == "user_image" ||
                         (kind == "user_voice" && request_frame["payload"].value("phase", std::string{}) == "finalize");
    const auto message_id =
        kind == "user_voice"
            ? request_frame["payload"].value("upload_id", request_frame["client_msg_id"].get<std::string>())
            : request_frame["client_msg_id"].get<std::string>();
    auto message = outgoing_message(message_id,
                                    kind == "user_text"    ? "text"
                                    : kind == "user_image" ? "image"
                                                           : "voice",
                                    request_frame["payload"].value("text", std::string{}));
    const auto retained_bytes = estimate_retained_json_bytes(request_frame);
    auto operation = [this, snapshot, request_frame = std::move(request_frame)]() mutable {
        if (!request_frame["payload"].contains("history_epoch"))
            request_frame["payload"]["history_epoch"] = context_.epoch();
        return send_durable_request(std::move(request_frame), Clock::now() + wire::kMessageLifetime, snapshot);
    };
    if (visible)
        return submit_tracked_delivery(std::move(message), std::move(operation), snapshot, retained_bytes);
    return outbox_.submit(std::move(operation), retained_bytes);
}
void DeliveryOutbox::queue_recovery() {
    std::uint64_t socket_generation;
    {
        std::lock_guard lock(context_.mutex_);
        socket_generation = context_.socket_generation_;
    }
    queue_recovery(socket_generation);
}
void DeliveryOutbox::queue_recovery(std::uint64_t socket_generation) {
    auth_session::Snapshot snapshot;
    {
        std::lock_guard lock(context_.mutex_);
        if (!context_.active_socket(socket_generation) || !context_.ready_ || !context_.authenticated_ ||
            !context_.connection_snapshot_)
            return;
        snapshot = *context_.connection_snapshot_;
        if (recovered_connection_generation_ == socket_generation ||
            (recovery_queued_ && queued_connection_generation_ == socket_generation))
            return;
        recovery_queued_ = true;
        queued_connection_generation_ = socket_generation;
    }
    try {
        outbox_.submit([this, snapshot, socket_generation] {
            bool recovered = false;
            bool failed = false;
            try {
                context_.update_epoch(context_.sync_for(snapshot,
                                                        [&] {
                                                            return context_.sync_->synchronize();
                                                        }),
                                      snapshot,
                                      socket_generation);
                const auto recovery_epoch = context_.epoch();
                auto requests = context_.sync_for(snapshot, [&] {
                    return context_.sync_->list_pending();
                });
                for (auto& pending : requests) {
                    {
                        std::lock_guard lock(context_.mutex_);
                        if (context_.socket_generation_ != socket_generation ||
                            !context_.active_socket(socket_generation))
                            break;
                    }
                    if (!context_.is_current_identity(snapshot))
                        break;
                    if (!pending.receipt.is_null())
                        continue;
                    if (!pending.body.is_object() || !pending.body.contains("client_msg_id"))
                        continue;
                    const Json owner{{"server", snapshot.server}, {"user", snapshot.tokens.user_id}};
                    // 仅重发属于当前账号的消息。
                    if (pending.body.value("_auth_owner", Json{}) != owner)
                        continue;
                    // 缺少创建时间时无法验证消息有效期。
                    if (!pending.body.contains("client_created_at_ms")) {
                        context_.sync_for(snapshot, [&] {
                            return context_.sync_->remove_pending(pending.request_id);
                        });
                        continue;
                    }
                    const auto pending_epoch = !pending.epoch.empty()
                                                   ? pending.epoch
                                                   : (pending.body.contains("payload") &&
                                                              pending.body["payload"].is_object()
                                                          ? pending.body["payload"].value("history_epoch",
                                                                                             std::string{})
                                                          : std::string{});
                    if (!recovery_epoch.empty() && pending_epoch != recovery_epoch) {
                        context_.alert("CHAT_RECOVER_EPOCH",
                                       pending.request_id + " belongs to history epoch " + pending_epoch +
                                           " while current epoch is " + recovery_epoch);
                        continue;
                    }
                    try {
                        auto frame = pending.body;
                        frame.erase("_auth_owner");
                        send_durable_request(frame, Clock::now() + wire::kMessageLifetime, snapshot, socket_generation);
                    } catch (const std::exception& error) {
                        {
                            std::lock_guard lock(context_.mutex_);
                            if (context_.socket_generation_ != socket_generation ||
                                !context_.active_socket(socket_generation))
                                break;
                        }
                        failed = true;
                        if (context_.is_current_identity(snapshot))
                            context_.alert("CHAT_RECOVER", error.what());
                    }
                }
                const bool current_identity = context_.is_current_identity(snapshot);
                std::lock_guard lock(context_.mutex_);
                recovered = !failed && current_identity && context_.socket_generation_ == socket_generation &&
                            context_.active_socket(socket_generation);
            } catch (const std::exception& error) {
                if (context_.is_current_identity(snapshot))
                    context_.alert("CHAT_SYNC", error.what());
            } catch (...) {
                context_.alert("CHAT_SYNC", "unknown recovery failure");
            }
            {
                std::lock_guard lock(context_.mutex_);
                if (queued_connection_generation_ == socket_generation) {
                    recovery_queued_ = false;
                    queued_connection_generation_ = UINT64_MAX;
                }
                if (recovered)
                    recovered_connection_generation_ = socket_generation;
            }
            // 新 socket 的恢复排在旧任务退出之后，避免旧任务跨连接发送或占住唯一执行器。
            if (context_.chat_ready()) {
                std::uint64_t current_generation;
                {
                    std::lock_guard lock(context_.mutex_);
                    current_generation = context_.socket_generation_;
                }
                if (current_generation != socket_generation)
                    queue_recovery(current_generation);
            }
        });
    } catch (const std::exception& error) {
        {
            std::lock_guard lock(context_.mutex_);
            if (queued_connection_generation_ == socket_generation) {
                recovery_queued_ = false;
                queued_connection_generation_ = UINT64_MAX;
            }
        }
        context_.alert("CHAT_RECOVER", error.what());
    } catch (...) {
        {
            std::lock_guard lock(context_.mutex_);
            if (queued_connection_generation_ == socket_generation) {
                recovery_queued_ = false;
                queued_connection_generation_ = UINT64_MAX;
            }
        }
        context_.alert("CHAT_RECOVER", "recovery queue rejected work");
    }
}

} // namespace agentluo::chat::detail
