#pragma once
#include <agentluo/contracts/message.hpp>
#include <agentluo/contracts/json.hpp>
#include <agentluo/contracts/media.hpp>
#include <cstddef>
#include <cstdint>
#include <future>
#include <optional>
#include <string>
#include <vector>

namespace agentluo {
struct CacheResetEvent {
    static constexpr const char* kEventId = "agentluo.cache_reset.v1";
    std::string old_epoch, history_epoch;
};
// 历史代次由 old_epoch 切换为 history_epoch，订阅者须丢弃旧代次历史视图。
// 普通媒体缓存淘汰不发布此事件。
using HistoryEpochChangedEvent = CacheResetEvent;

struct PendingRequest {
    std::string request_id, epoch;
    Json body = Json::object(), receipt = nullptr;
};

struct HistoryPage {
    int protocol_version{2};
    std::string history_epoch;
    std::vector<ChatMessageItem> items;
    Json covered_range = Json::object();
    bool has_more{false};
};

struct ServerAckEvent {
    static constexpr const char* kEventId = "agentluo.server_ack.v1";
    std::string reply_to;
    Json receipt = Json::object();
};

class ISyncService {
  public:
    static constexpr const char* kServiceId = "agentluo.sync.v1";
    virtual ~ISyncService() = default;
    virtual std::future<Json> synchronize() = 0;
    virtual std::future<HistoryPage> fetch_page(std::optional<std::int64_t> through_index, std::size_t count) = 0;
    virtual std::future<void>
    apply_committed_message(std::string epoch, std::int64_t latest_index, ChatMessageItem item) = 0;
    // 普通可选缓存无法腾出容量时返回空路径，assistant_tts 受保护且容量不足时失败。
    virtual std::future<std::string>
    store_media(std::string uuid, std::string purpose, std::vector<std::byte> bytes, std::string ext) = 0;
    virtual std::future<std::string> get_media_path(std::string uuid, std::string purpose) = 0;
    virtual std::future<std::string> fetch_media_if_needed(std::string uuid, std::string purpose) = 0;
    virtual std::future<void> put_pending(PendingRequest request) = 0;
    virtual std::future<void> confirm_pending(std::string request_id, Json receipt) = 0;
    // 包含未确认请求和携带 receipt 的已确认记录，调用者应检查 receipt 后决定是否重发。
    virtual std::future<std::vector<PendingRequest>> list_pending() = 0;
    // 删除整条记录（包括已确认回执），记录不存在时成功，重复删除幂等。
    // 取消未确认请求应使用 IPendingCancellation，以免误删并发到达的确认回执。
    virtual std::future<void> remove_pending(std::string request_id) = 0;
    virtual std::future<std::vector<ChatMessageItem>> cached_history(std::int64_t before_index, std::size_t limit) = 0;
    virtual std::future<MediaCacheStats> cache_stats() = 0;
    virtual std::future<void> set_cache_quota_mib(std::uint64_t mib) = 0;
    // scope: all|image|user_audio。assistant_tts 始终受保护，配额淘汰也不例外。
    virtual std::future<void> prune_cache(std::string scope) = 0;
};
}
