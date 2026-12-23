#include "module_graph.hpp"
#include <agentluo/kernel/kernel_events.hpp>
#include <algorithm>
#include <set>
#include <stdexcept>

namespace agentluo::detail {
std::vector<std::string> ModuleGraph::sort_modules(const std::map<std::string, LoadedModule*>& modules,
                                                   const ServiceRegistry& services) const {
    std::map<std::string, std::pair<std::string, int>> providers;
    for (const auto& [id, e] : modules) {
        for (const auto& service : e->manifest.provides_services) {
            if (service.service_id.empty() || service.interface_version < 1)
                throw std::runtime_error("invalid service descriptor: " + id);
            if (!providers.emplace(service.service_id, std::make_pair(id, service.interface_version)).second)
                throw std::runtime_error("duplicate service provider: " + service.service_id);
        }
    }
    std::map<std::string, int> marks;
    std::vector<std::string> sorted;
    std::function<void(const std::string&)> visit = [&](const std::string& id) {
        if (!modules.contains(id))
            throw std::runtime_error("missing required module: " + id);
        if (marks[id] == 1)
            throw std::runtime_error("cyclic module dependency at: " + id);
        if (marks[id] == 2)
            return;
        marks[id] = 1;
        const auto& m = modules.at(id)->manifest;
        for (const auto& dep : m.requires_mods)
            visit(resolve_module_alias(dep));
        for (const auto& dep : m.optional_mods) {
            const auto resolved = resolve_module_alias(dep);
            if (modules.contains(resolved))
                visit(resolved);
        }
        for (const auto& dep : m.service_dependencies) {
            if (dep.service_id.empty() || dep.min_version < 1)
                throw std::runtime_error("invalid service dependency: " + id);
            auto provider = providers.find(dep.service_id);
            if (provider == providers.end() || provider->second.second < dep.min_version) {
                if (dep.required && provider == providers.end() && dep.min_version == 1 &&
                    services.contains_host_service(dep.service_id))
                    continue;
                if (dep.required)
                    throw std::runtime_error("missing required service: " + dep.service_id + " for " + id);
            } else {
                const auto& provider_id = provider->second.first;
                const auto existing = loaded.find(provider_id);
                // Pending providers are checked after activation. An existing
                // provider must already fulfill its contract before any new init.
                if (dep.required && existing != loaded.end() &&
                    existing->second.get() == modules.at(provider_id) &&
                    !services.contains_module_service(dep.service_id, provider_id))
                    throw std::runtime_error("required service unavailable at runtime: " + dep.service_id +
                                             " for " + id);
                if (provider_id != id)
                    visit(provider_id);
            }
        }
        marks[id] = 2;
        sorted.push_back(id);
    };
    for (const auto& [id, e] : modules) {
        (void)e;
        visit(id);
    }
    return sorted;
}
std::string ModuleGraph::resolve_module_alias(const std::string& id) const {
    std::string resolved = id;
    std::set<std::string> seen;
    while (aliases.contains(resolved) && seen.insert(resolved).second)
        resolved = aliases.at(resolved);
    return resolved;
}
bool ModuleGraph::depends_on(const LoadedModule& consumer, const LoadedModule& provider, bool required_only) const {
    const auto& m = consumer.manifest;
    auto contains = [&](const auto& ids) {
        return std::any_of(ids.begin(), ids.end(), [&](const auto& id) {
            return id == provider.manifest.id || resolve_module_alias(id) == provider.manifest.id;
        });
    };
    if (contains(m.requires_mods) || (!required_only && contains(m.optional_mods)))
        return true;
    for (const auto& dep : m.service_dependencies)
        if (!required_only || dep.required)
            for (const auto& service : provider.manifest.provides_services)
                if (dep.service_id == service.service_id && service.interface_version >= dep.min_version)
                    return true;
    return false;
}
void ModuleGraph::validate_services(const LoadedModule& module,
                                    const std::map<std::string, LoadedModule*>& modules,
                                    const ServiceRegistry& services) const {
    for (const auto& service : module.manifest.provides_services)
        if (!services.contains_module_service(service.service_id, module.manifest.id))
            throw std::runtime_error("declared service not registered by provider: " + service.service_id +
                                     " for " + module.manifest.id);
    for (const auto& dep : module.manifest.service_dependencies) {
        if (!dep.required)
            continue;
        bool declared = false;
        bool available = false;
        for (const auto& [id, provider] : modules)
            for (const auto& service : provider->manifest.provides_services)
                if (service.service_id == dep.service_id) {
                    declared = true;
                    available = service.interface_version >= dep.min_version &&
                                services.contains_module_service(dep.service_id, id);
                }
        if (!declared)
            available = dep.min_version == 1 && services.contains_host_service(dep.service_id);
        if (!available)
            throw std::runtime_error("required service unavailable at runtime: " + dep.service_id +
                                     " for " + module.manifest.id);
    }
}
void ModuleGraph::refresh_degraded(EventBus& events, const ServiceRegistry& services) {
    std::map<std::string, std::pair<std::string, int>> providers;
    for (const auto& [id, e] : loaded) {
        for (const auto& service : e->manifest.provides_services)
            providers.emplace(service.service_id, std::make_pair(id, service.interface_version));
    }
    for (const auto& id : order) {
        auto& e = *loaded.at(id);
        std::vector<std::string> missing;
        for (const auto& dep : e.manifest.service_dependencies) {
            if (dep.required)
                continue;
            const auto provider = providers.find(dep.service_id);
            // A declared module provider controls version checks. Registry lookup
            // applies only without a module declaration, and establishes host v1.
            const bool available = provider != providers.end()
                                       ? provider->second.second >= dep.min_version &&
                                             services.contains_module_service(dep.service_id, provider->second.first)
                                       : dep.min_version == 1 && services.contains_host_service(dep.service_id);
            if (!available)
                missing.push_back(dep.service_id);
        }
        const bool changed = missing != e.degraded;
        e.degraded = std::move(missing);
        e.detail.clear();
        for (const auto& dep : e.degraded) {
            if (!e.detail.empty())
                e.detail += ", ";
            e.detail += dep;
        }
        if (!e.detail.empty())
            e.detail = "missing optional services: " + e.detail;
        if (changed && !e.degraded.empty()) {
            try {
                events.publish(ModuleDegradedEvent{id, e.degraded, e.detail});
            } catch (...) {
            }
        }
    }
}
std::vector<std::string> ModuleGraph::impact(const std::string& id) const {
    const auto target = resolve_module_alias(id);
    if (!loaded.contains(target))
        return {};
    // Topological order guarantees all providers precede each consumer.
    std::vector<std::string> affected;
    for (const auto& current : order) {
        const auto& consumer = *loaded.at(current);
        if (current == target || std::any_of(affected.begin(), affected.end(), [&](const auto& provider) {
                return depends_on(consumer, *loaded.at(provider), false);
            }))
            affected.push_back(current);
    }
    return affected;
}
void ModuleGraph::remove_aliases(const std::string& id) {
    std::vector<std::string> obsolete;
    for (const auto& [alias, target] : aliases)
        if (resolve_module_alias(alias) == id)
            obsolete.push_back(alias);
    for (const auto& alias : obsolete)
        aliases.erase(alias);
}
}
