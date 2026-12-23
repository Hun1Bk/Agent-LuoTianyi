#pragma once
#include <agentluo/contracts/json.hpp>
#include <string>
#include <utility>

namespace agentluo {
struct ConnectionStateEvent {
    static constexpr const char* kEventId = "agentluo.connection_state.v1";
    std::string channel, state, detail;
};

struct SensorEvent {
    static constexpr const char* kEventId = "agentluo.sensor.v1";
    std::string kind;
    Json payload = Json::object();
};

// 显示消息沿用 SensorEvent 载体和订阅 ABI，必须按 kind 精确识别。
namespace display_events {
inline constexpr char kCommandKind[] = "display.control";
inline constexpr char kStateKind[] = "display.state";
inline constexpr char kResultKind[] = "display.control.result";

inline SensorEvent command(Json payload) {
    return {kCommandKind, std::move(payload)};
}
inline SensorEvent state(Json payload) {
    return {kStateKind, std::move(payload)};
}
inline SensorEvent result(Json payload) {
    return {kResultKind, std::move(payload)};
}
inline bool is_command(const SensorEvent& event) {
    return event.kind == kCommandKind;
}
inline bool is_state(const SensorEvent& event) {
    return event.kind == kStateKind;
}
inline bool is_result(const SensorEvent& event) {
    return event.kind == kResultKind;
}
} // namespace display_events

struct TouchEvent {
    static constexpr const char* kEventId = "agentluo.touch.v1";
    std::string region, action;
    float x{}, y{};
};

struct SystemAlertEvent {
    static constexpr const char* kEventId = "agentluo.system_alert.v1";
    std::string level, code, message;
};

// 仅用于标记本地 IPC 网关是否存在的契约。命令仍使用 EventBus
// 动作或 NDJSON RPC；此标记绝不跨模块 ABI 暴露套接字。
class ILocalIpcService {
  public:
    static constexpr const char* kServiceId = "agentluo.local_ipc.v1";
    virtual ~ILocalIpcService() = default;
};
}
