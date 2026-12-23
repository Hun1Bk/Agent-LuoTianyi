/**
 * 依赖模块内快照桥接与声明式组件，以大数字仪表与 2x2 家电大开关卡片展示环境感知与智能家居。
 */
#include "builtin_plugins.hpp"
#include <agentluo/contracts/json.hpp>
#include <agentluo/contracts/system.hpp>
#include <agentluo/contracts/ui_layout.hpp>
#include <agentluo/contracts/ui_shell.hpp>
#include <iomanip>
#include <sstream>
#include <string>
#include <utility>

namespace agentluo::ui_shell::builtin {
namespace {
std::string format_sensor_number(const Json& val, const char* unit) {
    if (val.is_number()) {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(val.is_number_integer() ? 0 : 1) << val.get<double>() << unit;
        return oss.str();
    }
    return val.dump() + unit;
}
} // 匿名命名空间

void register_sensors(IUiShellService& shell, Bridge bridge) {
    auto plugin =
        descriptor(bridge, "builtin.sensors", "环境与家居", UiSlot::DockDrawer, 40, {"agentluo.local_ipc.v1"});
    plugin.icon = "sensors";
    // SensorEvent 会复制到桥接快照中，不受可见性影响。
    // 即使此抽屉隐藏，UiShellCore 仍在同一总线上消费 lux。
    plugin.schema_provider = [bridge] {
        const auto sensor_snapshot = bridge->snapshot().value("sensors", Json::object());
        Json metrics = Json::array();

        const auto add_metric = [&](const char* id, const char* label, const char* key, const char* unit,
                                    const char* ok_sub, const char* pending_sub) {
            const auto reading = sensor_snapshot.value(id, Json::object());
            const bool ready = reading.is_object() && reading.contains(key) && !reading[key].is_null();
            std::string display = "待接入";
            if (ready) {
                if (std::string(key) == "present" && reading[key].is_boolean())
                    display = reading[key].get<bool>() ? "有人在场" : "当前无人";
                else
                    display = format_sensor_number(reading[key], unit);
            }
            metrics.push_back({{"id", id},
                               {"label", label},
                               {"value", display},
                               {"sub", ready ? ok_sub : pending_sub},
                               {"pending", !ready}});
        };

        add_metric("temperature", "室内温度", "celsius", " °C", "AHT30 正常", "AHT30 未接入");
        add_metric("humidity", "相对湿度", "percent", " %", "舒适区间", "湿度计未接入");
        add_metric("light", "环境光照", "lux", " lux", "BH1750 就绪", "BH1750 未接入");
        add_metric("presence", "人体存在", "present", "", "LD2410C 正常", "LD2410C 未接入");

        Json switches = Json::array();
        const auto gateway = sensor_snapshot.value("gateway", Json::object());
        for (const auto& [id, name] : {std::pair{"desk_light", "书台灯"},
                                       {"air_conditioner", "空调"},
                                       {"curtain", "电动窗帘"},
                                       {"power_strip", "桌面排插"}}) {
            const auto device = gateway.value(id, Json::object());
            const bool on = device.value("on", false);
            switches.push_back({{"id", id},
                                {"label", device.value("name", std::string(name))},
                                {"on", on},
                                {"sub", on ? "网关回报 · 已开启" : "网关回报 · 已关闭"},
                                {"action", "sensors.switch"}});
        }
        return Json{{"blocks",
                     Json::array({Json{{"type", "section"}, {"text", "实时环境传感器"}},
                                  Json{{"type", "metrics_grid"}, {"columns", 2}, {"items", metrics}},
                                  Json{{"type", "section"}, {"text", "智能家电网关（点按切换）"}},
                                  Json{{"type", "switch_grid"}, {"columns", 2}, {"items", switches}}})}};
    };
    shell.register_plugin(std::move(plugin));
}
} // 命名空间 agentluo::ui_shell::builtin
