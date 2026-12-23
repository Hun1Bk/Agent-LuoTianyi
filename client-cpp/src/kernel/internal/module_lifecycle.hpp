#pragma once
#include "module_graph.hpp"
#include <string>

namespace agentluo::detail {
struct ModuleLifecycle {
    EventBus& events;
    ServiceRegistry& services;
    void lifecycle(const LoadedModule&, const char* state) noexcept;
    void activate(LoadedModule&);
    void dispose(std::unique_ptr<LoadedModule>, std::string* failures = nullptr) noexcept;
    void clear(ModuleGraph&) noexcept;
};
}
