#include "module_lifecycle.hpp"
#include "library_retirement.hpp"
#include <agentluo/kernel/kernel_events.hpp>
#include <agentluo/kernel/logger.hpp>
#include <stdexcept>

namespace agentluo::detail {
namespace {
void advance(detail::LifecyclePolicy& policy, detail::LifecycleState next) {
    if (!policy.advance(next))
        throw std::logic_error("invalid module lifecycle transition");
}
void cleanup_error(const std::string& id, const char* message, std::string* failures) noexcept {
    if (failures) {
        try {
            if (!failures->empty())
                failures->append("; ");
            failures->append(id).append(": ").append(message);
        } catch (...) {
        }
    }
    try {
        log(LogLevel::Error, id, message);
    } catch (...) {
    }
}
}
void ModuleLifecycle::lifecycle(const LoadedModule& e, const char* state) noexcept {
    if (e.preflight_only)
        return;
    try {
        events.publish(ModuleLifecycleEvent{e.manifest.id, state, {}});
    } catch (...) {
    }
}
void ModuleLifecycle::activate(LoadedModule& e) {
    ResourceScope scope(e.identity);
    advance(e.lifecycle, detail::LifecycleState::Initializing);
    e.module->init(*e.context);
    advance(e.lifecycle, detail::LifecycleState::Initialized);
    lifecycle(e, "initialized");
    advance(e.lifecycle, detail::LifecycleState::Starting);
    e.module->start();
    advance(e.lifecycle, detail::LifecycleState::Started);
    lifecycle(e, "started");
}
void ModuleLifecycle::dispose(std::unique_ptr<LoadedModule> e, std::string* failures) noexcept {
    if (!e)
        return;
    {
        e->alive->store(false);
        ResourceScope scope(std::move(e->identity));
        if (e->module) {
            bool published_stopped = false;
            if (e->lifecycle.needs_stop()) {
                e->lifecycle.advance(detail::LifecycleState::Stopping);
                bool stopped = false;
                try {
                    e->module->stop();
                    stopped = true;
                } catch (...) {
                    cleanup_error(e->manifest.id, "stop threw", failures);
                }
                e->lifecycle.advance(detail::LifecycleState::Stopped);
                if (stopped) {
                    lifecycle(*e, "stopped");
                    published_stopped = true;
                }
            }
            if (e->lifecycle.needs_shutdown()) {
                // init may have registered host callbacks before throwing. Prepared
                // candidates have no cleanup obligation and must not revoke peers.
                if (!published_stopped)
                    lifecycle(*e, "cleanup");
                try {
                    events.remove_owner(e->manifest.id);
                } catch (...) {
                    cleanup_error(e->manifest.id, "event cleanup threw", failures);
                }
                e->lifecycle.advance(detail::LifecycleState::ShuttingDown);
                bool shutdown = false;
                try {
                    e->module->shutdown();
                    shutdown = true;
                } catch (...) {
                    cleanup_error(e->manifest.id, "shutdown threw", failures);
                }
                e->lifecycle.advance(detail::LifecycleState::Shutdown);
                if (shutdown)
                    lifecycle(*e, "shutdown");
                try {
                    services.remove_owner(e->manifest.id);
                } catch (...) {
                    cleanup_error(e->manifest.id, "service cleanup threw", failures);
                }
            }
            bool destroyed = false;
            try {
                e->destroy(e->module);
                destroyed = true;
            } catch (...) {
                cleanup_error(e->manifest.id, "destroy threw", failures);
            }
            e->module = nullptr;
            if (destroyed)
                lifecycle(*e, "destroyed");
        }
    }
    e->lifecycle.advance(detail::LifecycleState::Retired);
    lifecycle(*e, "unloaded");
    e.reset();
    collect_libraries();
}
void ModuleLifecycle::clear(ModuleGraph& graph) noexcept {
    while (!graph.order.empty()) {
        auto node = graph.loaded.extract(graph.order.back());
        graph.order.pop_back();
        dispose(std::move(node.mapped()));
    }
    graph.aliases.clear();
}
}
