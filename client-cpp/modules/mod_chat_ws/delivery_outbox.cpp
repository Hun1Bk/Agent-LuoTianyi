#include "delivery_outbox.hpp"
#include <agentluo/contracts/pending_cancellation.hpp>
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
        context_.update_history_epoch(context_.await_with_identity_check(snapshot, [&] {
                                          return context_.sync_->synchronize();
                                      }),
                                      snapshot);
        frame["payload"]["history_epoch"] = context_.history_epoch();
    }
    auto stored = frame;
    stored["_auth_owner"] = {{"server", snapshot.server}, {"user", snapshot.tokens.user_id}};
    context_.await_with_identity_check(snapshot, [&] {
        return context_.sync_->put_pending(
            {id, frame.at("payload").value("history_epoch", context_.history_epoch()), stored, nullptr});
    });
}

// One registration spans readiness, transmit, ACK timeout and backoff. All waits
// use the same predicate lock as the final pre-send check in send_frame_for_session().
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
               (recovery_generation && (!context_.is_socket_generation_active(*recovery_generation) ||
                                        context_.socket_generation_ != *recovery_generation)) ||
               ack.ready() ||
               (phase == WaitPhase::Connection && ready) || (phase == WaitPhase::Receipt && !ready);
    });
    if (!context_.is_current_identity(snapshot))
        throw std::runtime_error("authentication identity changed");
    if (ack.ready())
        return ack.take();
    if (context_.stopped_ || context_.fatal_)
        throw std::runtime_error("chat stopped or authentication failed");
    if (recovery_generation && (!context_.is_socket_generation_active(*recovery_generation) ||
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
    return send_prepared_request(std::move(frame), deadline, snapshot, recovery_generation);
}
Json DeliveryOutbox::send_prepared_request(Json frame,
                                           Clock::time_point deadline,
                                           const auth_session::Snapshot& snapshot,
                                           std::optional<std::uint64_t> recovery_generation) {
    context_.validate(snapshot);
    const auto id = frame.at("client_msg_id").get<std::string>();
    AckRegistration ack(context_.acknowledgements_, context_.mutex_, id, snapshot.generation);
    auto confirmed_receipt = [&]() -> Json {
        auto receipt = context_.find_pending_receipt(
            snapshot, id, frame.at("payload").value("history_epoch", std::string{}));
        if (receipt.is_object() && receipt.value("ok", false))
            return receipt;
        return nullptr;
    };
    auto cancel_unconfirmed = [&]() -> Json {
        auto* cancellation = dynamic_cast<agentluo::IPendingCancellation*>(context_.sync_.get());
        if (!cancellation)
            return confirmed_receipt();
        return context_.await_with_identity_check(snapshot, [&] { return cancellation->cancel_unconfirmed(id); });
    };
    std::optional<Json> reply;
    // A committed echo can finish before the ACK registration is installed.
    if (auto receipt = confirmed_receipt(); !receipt.is_null())
        return receipt;
    try {
        for (int attempt = 0; attempt <= wire::kRetryCount; ++attempt) {
            if (recovery_generation) {
                std::lock_guard lock(context_.mutex_);
                if (context_.socket_generation_ != *recovery_generation ||
                    !context_.is_socket_generation_active(*recovery_generation))
                    throw std::runtime_error("chat connection changed during recovery");
            }
            if (!reply)
                reply = await_reply(ack, snapshot, deadline, WaitPhase::Connection, recovery_generation);
            if (!reply && Clock::now() < deadline) {
                auto outgoing = outgoing_frame(frame);
                const bool sent = context_.send_frame_for_session(outgoing, snapshot, &ack, deadline);
                auto until = sent ? Clock::now() + std::chrono::milliseconds(ack_timeout_ms_) : Clock::now();
                reply = await_reply(ack, snapshot, std::min(until, deadline), WaitPhase::Receipt, recovery_generation);
            }
            if (reply && reply->value("ok", false)) {
                context_.await_with_identity_check(snapshot, [&] {
                    return context_.sync_->confirm_pending(id, *reply);
                });
                return std::move(*reply);
            }
            if (reply && !reply->value("retryable", false)) {
                auto receipt = cancel_unconfirmed();
                if (receipt.is_object() && receipt.value("ok", false))
                    return receipt;
                context_.alert("CHAT_NACK", reply->dump());
                throw ProtocolError(400, *reply);
            }
            if (attempt == wire::kRetryCount || Clock::now() >= deadline)
                break;
            const auto backoff = Clock::now() + std::chrono::seconds(std::min(2 << attempt, 30));
            reply = await_reply(ack, snapshot, std::min(deadline, backoff), WaitPhase::Backoff, recovery_generation);
        }
        auto receipt = cancel_unconfirmed();
        if (receipt.is_object() && receipt.value("ok", false))
            return receipt;
        context_.alert("CHAT_RETRY_EXHAUSTED", id);
        throw std::runtime_error("message retry/240s lifetime exhausted");
    } catch (...) {
        // Disconnect and maintenance failures cannot reverse a stored success.
        try {
            if (auto receipt = confirmed_receipt(); !receipt.is_null())
                return receipt;
        } catch (...) {
        }
        throw;
    }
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
    const auto deadline = Clock::now() + wire::kMessageLifetime;
    using PreparedTransaction = std::pair<Json, Clock::time_point>;
    auto prepared = std::make_shared<std::promise<PreparedTransaction>>();
    auto preparation = prepared->get_future();
    auto operation = [this, snapshot, preparation = std::move(preparation)]() mutable {
        auto [frame, deadline] = preparation.get();
        return send_prepared_request(std::move(frame), deadline, snapshot);
    };
    // 先预留有界发送队列，拒绝的请求不能在后台落盘并被恢复发送。
    std::future<Json> result;
    if (visible)
        result = submit_tracked_delivery(std::move(message), std::move(operation), snapshot, retained_bytes);
    else
        result = outbox_.submit(std::move(operation), retained_bytes);
    try {
        persistence_.submit(
            [this, snapshot, prepared, deadline = deadline, request_frame = std::move(request_frame)]() mutable {
                try {
                    const auto request_id = request_frame.at("client_msg_id").get<std::string>();
                    if (!request_frame["payload"].contains("history_epoch"))
                        request_frame["payload"]["history_epoch"] = context_.history_epoch();
                    prepare_transaction(request_frame, request_id, deadline, snapshot);
                    prepared->set_value({std::move(request_frame), deadline});
                } catch (...) {
                    prepared->set_exception(std::current_exception());
                }
            },
            retained_bytes);
    } catch (...) {
        prepared->set_exception(std::current_exception());
        throw;
    }
    return result;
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
        if (!context_.is_socket_generation_active(socket_generation) || !context_.ready_ || !context_.authenticated_ ||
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
                context_.update_history_epoch(context_.await_with_identity_check(snapshot, [&] {
                                                  return context_.sync_->synchronize();
                                              }),
                                              snapshot,
                                              socket_generation);
                const auto recovery_epoch = context_.history_epoch();
                auto requests = context_.await_with_identity_check(snapshot, [&] {
                    return context_.sync_->list_pending();
                });
                for (auto& pending : requests) {
                    {
                        std::lock_guard lock(context_.mutex_);
                        if (context_.socket_generation_ != socket_generation ||
                            !context_.is_socket_generation_active(socket_generation))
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
                        if (auto* cancellation = dynamic_cast<agentluo::IPendingCancellation*>(context_.sync_.get()))
                            context_.await_with_identity_check(snapshot, [&] {
                                return cancellation->cancel_unconfirmed(pending.request_id);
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
                                !context_.is_socket_generation_active(socket_generation))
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
                            context_.is_socket_generation_active(socket_generation);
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
