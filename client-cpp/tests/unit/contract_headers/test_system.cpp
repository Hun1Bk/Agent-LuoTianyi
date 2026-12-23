#include <agentluo/contracts/system.hpp>

bool display_event_contract_holds() {
    using namespace agentluo;
    const Json payload = {{"action", "status"}, {"request_id", "probe"}};
    const auto command = display_events::command(payload);
    const auto state = display_events::state(payload);
    const auto result = display_events::result(payload);
    for (const auto& event : {SensorEvent{"ambient_light", payload},
                              SensorEvent{"display.control.extra", payload}, SensorEvent{"", payload}})
        if (display_events::is_command(event) || display_events::is_state(event) || display_events::is_result(event))
            return false;
    return command.kind == "display.control" && state.kind == "display.state" &&
           result.kind == "display.control.result" && command.payload == payload && state.payload == payload &&
           result.payload == payload && display_events::is_command(command) && display_events::is_state(state) &&
           display_events::is_result(result) && !display_events::is_state(command) &&
           !display_events::is_result(command) && !display_events::is_command(state) &&
           !display_events::is_result(state) && !display_events::is_command(result) &&
           !display_events::is_state(result);
}
