#pragma once
#include "inbound_dispatcher.hpp"

namespace agentluo::chat::detail {
enum class ConnectionExit { none, stopped, disconnected, superseded, transport_lost, refresh_requested, identity_changed };
enum class ReconnectAction { stop, wait_for_request, retry_now, wait_backoff };

constexpr ConnectionExit connection_exit(bool stopped,
                                         bool requested,
                                         bool reconnect_generation_matches,
                                         bool transport_lost,
                                         bool refresh_requested,
                                         bool identity_matches) {
    if (stopped)
        return ConnectionExit::stopped;
    if (!requested)
        return ConnectionExit::disconnected;
    if (!reconnect_generation_matches)
        return ConnectionExit::superseded;
    if (transport_lost)
        return ConnectionExit::transport_lost;
    if (refresh_requested)
        return ConnectionExit::refresh_requested;
    return identity_matches ? ConnectionExit::none : ConnectionExit::identity_changed;
}

constexpr ReconnectAction reconnect_action(bool stopped,
                                           bool requested,
                                           bool fatal,
                                           bool reconnect_generation_matches,
                                           bool identity_generation_matches) {
    if (stopped)
        return ReconnectAction::stop;
    if (!reconnect_generation_matches || !identity_generation_matches)
        return ReconnectAction::retry_now;
    if (!requested || fatal)
        return ReconnectAction::wait_for_request;
    return ReconnectAction::wait_backoff;
}

class ConnectionSupervisor {
    ChatContext& context_;
    DeliveryOutbox& deliveries_;
    InboundDispatcher& inbound_;
    std::thread connection_;
    void run_connection(int& delay_seconds);
    void refresh_connection();
    void supervise();

  public:
    ConnectionSupervisor(ChatContext&, DeliveryOutbox&, InboundDispatcher&, const Json&);
    bool stop();
    void connect();
    void disconnect();
    std::future<Json> prepare_call_switch(std::string character);
};
} // namespace agentluo::chat::detail
