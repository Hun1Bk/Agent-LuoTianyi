#include "store.hpp"
#include <agentluo/contracts/abi.hpp>
#include <agentluo/kernel/module_maintenance.hpp>
#include <agentluo/support/module_config.hpp>
namespace {
using namespace agentluo;
using sync_core::memory::MemorySync;
class MemorySyncModule final : public IModule, public IModuleMaintenance {
    std::shared_ptr<MemorySync> service_;

  public:
    std::shared_ptr<void> try_acquire_maintenance() override {
        struct Lease {
            std::shared_ptr<sync_core::PendingMaintenance> maintenance;
            bool acquired{};
            ~Lease() { if (acquired) maintenance->release(); }
        };
        if (!service_)
            return {};
        auto maintenance = service_->pending_maintenance();
        if (!maintenance)
            return {};
        auto lease = std::make_shared<Lease>();
        lease->maintenance = std::move(maintenance);
        lease->acquired = lease->maintenance->try_acquire();
        return lease->acquired ? lease : std::shared_ptr<void>{};
    }
    ModuleManifest manifest() const override {
        ModuleManifest manifest{"sync_memory"};
        manifest.provides_services = {{ISyncService::kServiceId, 1}};
        manifest.service_dependencies = {{IAuthService::kServiceId, 1, true},
                                         {auth_session::State::kServiceId, 1, true}};
        return manifest;
    }
    void init(ModuleContext& context) override {
        auto auth = context.services().find<IAuthService>();
        if (!auth)
            throw std::runtime_error("auth service missing");
        service_ = std::make_shared<MemorySync>(
            auth, context.event_bus(), runtime_config(context), auth_session::find(context.services()));
        context.services().register_service<ISyncService>(service_);
        try {
            context.services().register_service<sync_core::IPendingMaintenance>(service_->pending_maintenance());
        } catch (...) {
            context.services().unregister_service<ISyncService>();
            service_.reset();
            throw;
        }
    }
    void start() override {
    }
    void stop() override {
        if (service_)
            service_->stop();
    }
    void shutdown() override {
        service_.reset();
    }
};
} // 匿名命名空间
#if AGENTLUO_DYNAMIC_MODULES
AGENTLUO_EXPORT_CONTRACT_MODULE(MemorySyncModule)
#else
extern "C" agentluo::IModule* agentluo_create_sync_memory() {
    return new MemorySyncModule;
}
#endif
