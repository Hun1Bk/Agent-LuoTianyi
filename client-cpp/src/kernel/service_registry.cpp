/**
 * 依赖内核服务注册表与标准库容器，在锁外释放被移除的服务条目及其资源。
 */
#include <string>
#include <utility>
#include <agentluo/kernel/service_registry.hpp>
#include <vector>
namespace agentluo {
std::shared_ptr<ServiceRegistry::Entry>
ServiceRegistry::make_entry(std::shared_ptr<void> library, std::shared_ptr<void> service, std::string owner) {
    return std::make_shared<Entry>(Entry{std::move(library), std::move(service), std::move(owner), false, {}, {}});
}
bool ServiceRegistry::erase(const std::string& id, const ResourceIdentity& identity, const char* type_name) {
    std::shared_ptr<Entry> removed;
    {
        std::lock_guard lock(mutex_);
        auto it = entries_.find(id);
        if (it == entries_.end() || it->second->owner != identity.owner ||
            it->second->type_name != type_name ||
            it->second->instance_alive.owner_before(identity.instance_alive) ||
            identity.instance_alive.owner_before(it->second->instance_alive))
            return false;
        removed = std::move(it->second);
        entries_.erase(it);
    }
    return true;
}
void ServiceRegistry::remove_owner(const std::string& owner) {
    const auto identity = current_resource_identity();
    std::vector<std::shared_ptr<Entry>> removed;
    {
        std::lock_guard lock(mutex_);
        for (auto it = entries_.begin(); it != entries_.end();) {
            const bool same_instance =
                !it->second->instance_alive.owner_before(identity.instance_alive) &&
                !identity.instance_alive.owner_before(it->second->instance_alive);
            if (it->second->owner == owner &&
                (!(identity.instance_alive && identity.owner == owner) || same_instance)) {
                removed.push_back(std::move(it->second));
                it = entries_.erase(it);
            } else
                ++it;
        }
    }
}
}
