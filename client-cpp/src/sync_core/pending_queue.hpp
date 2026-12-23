#pragma once
#include <agentluo/support/sync/sync_budget.hpp>
#include <optional>
#include <string_view>

namespace agentluo::sync_core {
using Reserve = std::function<void(std::size_t)>;
class PendingQueue {
  protected:
    // Called inside the same write transaction as the message or epoch change.
    virtual void record_receipt(const std::string& id, const std::string& epoch, const Json& receipt) = 0;
    void reconcile_message(const Json& item, const std::string& epoch);
    static Json stale_receipt(const std::string& epoch);

  public:
    virtual ~PendingQueue() = default;
    void put_pending(PendingRequest request, const std::string& epoch);
    virtual void save_pending(PendingRequest request, const std::string& semantics) = 0;
    virtual void confirm_pending(const std::string& id, const Json& receipt) = 0;
    virtual std::vector<PendingRequest> list_pending(std::size_t base_bytes, const Reserve& reserve) = 0;
    // A missing epoch is used only by cancellation to preserve confirmed records across epochs.
    virtual Json find_pending_receipt(const std::string& id, std::optional<std::string_view> epoch,
                                      std::size_t base_bytes, const Reserve& reserve) = 0;
    virtual void remove_pending(const std::string& id) = 0;
};
} // namespace agentluo::sync_core
