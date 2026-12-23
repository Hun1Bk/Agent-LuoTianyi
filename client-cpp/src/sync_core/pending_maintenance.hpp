#pragma once
#include <agentluo/kernel/service_registry.hpp>
#include <mutex>

namespace agentluo::sync_core {
class IPendingMaintenance {
  public:
    static constexpr const char* kServiceId = "agentluo.sync.pending_maintenance.internal.v1";
    virtual ~IPendingMaintenance() = default;
    virtual bool try_acquire() = 0;
    virtual void release() noexcept = 0;
};
class PendingMaintenance final : public IPendingMaintenance {
  public:
    bool try_begin_write() {
        std::lock_guard lock(mutex_);
        if (maintenance_) return false;
        ++writers_;
        return true;
    }
    void finish_write() noexcept {
        std::lock_guard lock(mutex_);
        if (writers_) --writers_;
    }
    void set_has_unconfirmed(bool value) noexcept {
        std::lock_guard lock(mutex_);
        has_unconfirmed_ = value;
    }
    bool try_acquire() override {
        std::lock_guard lock(mutex_);
        if (maintenance_ || writers_ || has_unconfirmed_) return false;
        maintenance_ = true;
        return true;
    }
    void release() noexcept override {
        std::lock_guard lock(mutex_);
        maintenance_ = false;
    }
  private:
    std::mutex mutex_;
    std::size_t writers_{};
    bool maintenance_{};
    bool has_unconfirmed_{};
};
} // namespace agentluo::sync_core
