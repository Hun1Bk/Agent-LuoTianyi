#pragma once
#include <memory>

namespace agentluo {
// Optional interface discovered on an existing IModule with dynamic_cast.
// The guard owns all release state and must survive destruction of the module.
// Null denies maintenance. Throwing must undo partially acquired resources.
class IModuleMaintenance {
  public:
    virtual ~IModuleMaintenance() = default;
    virtual std::shared_ptr<void> try_acquire_maintenance() = 0;
};
}
