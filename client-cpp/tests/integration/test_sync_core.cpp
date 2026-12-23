#include "auth/test_auth.hpp"
#include "sync_config.hpp"
#include "sync_service.hpp"
#include <gtest/gtest.h>

namespace {
using namespace agentluo;
using namespace agentluo::sync_contract;

TEST(SyncCore, UnixSecondsAndUtcCalendarDates) {
    EXPECT_DOUBLE_EQ(message_time(42.125), 42.125);
    EXPECT_DOUBLE_EQ(message_time("1970-01-01 00:00:01.000001"), 1.000001);
    EXPECT_DOUBLE_EQ(message_time("2000-02-29T00:00:00Z"), 951782400);
    EXPECT_DOUBLE_EQ(message_time("1970-01-01T00:00:00-01:30"), 5400);
    EXPECT_DOUBLE_EQ(message_time("1970-01-01T01:30:00.05+01:30"), 0.05);
    for (auto text : {"2100-02-29 12:00:00", "2024-04-31 00:00:00", "2024-01-01T00:00:00.",
                      "2024-01-01T00:00:00.0000000", "2024-01-01T00:00:00+24:00", "2024-01-01T24:00:00",
                      "2024-01-01T00:00:00Zextra", "2024-01-01T00:00:00+00:60"})
        EXPECT_THROW(message_time(text), std::invalid_argument) << text;
    EXPECT_THROW(message_time(-1), std::invalid_argument);
}
TEST(SyncCore, CoverageUsesOpenLowerClosedUpperBounds) {
    const Coverage ranges{{0, 2}, {5, 9}, {14, 15}};
    EXPECT_EQ(find_coverage_gap(ranges, 0, 15), (Range{9, 14}));
    EXPECT_EQ(find_coverage_gap(ranges, 4, 8), (Range{4, 5}));
    EXPECT_TRUE(is_range_covered(ranges, 5, 9));
    EXPECT_FALSE(is_range_covered(ranges, 4, 9));
    EXPECT_EQ(merge_coverage(ranges, {2, 14}), (Coverage{{0, 15}}));
    EXPECT_EQ(subtract_coverage(ranges, {6, 7}), (Coverage{{0, 2}, {5, 6}, {7, 9}, {14, 15}}));
    EXPECT_EQ(subtract_coverage(ranges, {1, 15}), (Coverage{{0, 1}}));
}
TEST(SyncCore, RejectsInvalidStateAndPaginationProofs) {
    Json state{{"character_id", "c"}, {"user_id", "u"}, {"history_epoch", "e"}, {"latest_index", 5}};
    EXPECT_THROW(validate_history_state(state, "other"), std::runtime_error);
    EXPECT_THROW(validate_history_state(state, "c", "e", 6), std::runtime_error);
    EXPECT_NO_THROW(validate_history_state(state, "c", "previous", 6));
    state["latest_index"] = -1;
    EXPECT_THROW(validate_history_state(state, "c"), std::invalid_argument);
    Json page{{"history_epoch", "e"}, {"covered_range", {{"after_index", 0}, {"through_index", 5}}},
              {"items", Json::array({{{"uuid", "a"}, {"timestamp", 1}, {"index", 2}},
                                     {{"uuid", "b"}, {"timestamp", 2}, {"index", 5}}})}};
    auto validate = [](const Json& value) { return validate_history_page(value, "e", {0, 5}, 2); };
    EXPECT_EQ(validate(page), (Range{0, 5}));
    for (const auto& patch : {Json{{"protocol_version", 1}}, Json{{"snapshot_latest_index", 4}},
                              Json{{"has_more", true}}, Json{{"next_boundary", 1}}, Json{{"items", Json::object()}}}) {
        auto bad = page;
        bad.update(patch);
        EXPECT_THROW(validate(bad), std::runtime_error);
    }
    page["items"][1]["index"] = 1;
    EXPECT_THROW(validate(page), std::runtime_error);
    page["items"][1]["index"] = 5;
    page["items"][1]["uuid"] = "a";
    EXPECT_THROW(validate(page), std::runtime_error);
}
TEST(SyncCore, AccountScopeSeparatesComponents) {
    const sync_core::AccountScope a{"server", "ab", "c"}, b{"server", "a", "bc"};
    EXPECT_NE(a.key(), b.key());
}
class ReceiptStore final : public sync_core::HistoryStore {
  public:
    std::string id{"request"}, receipt_epoch{"previous"};
    Json receipt{{"ok", true}};
    bool removed{};
    ReceiptStore() : HistoryStore(sync_core::SyncConfig(Json::object(), true)) {
    }
    void open_account(const sync_core::AccountScope& account, const std::function<std::string()>&) override {
        scope_ = account.key();
    }
    void set_epoch(const std::string&, std::int64_t) override {
    }
    sync_core::Coverage coverage() override {
        return {};
    }
    std::vector<ChatMessageItem> load_local_window(std::int64_t, std::int64_t, std::size_t) override {
        return {};
    }
    void commit_history_page(std::span<const Json>, sync_core::Range, std::int64_t, std::size_t, std::int64_t) override {
    }
    void save_pending(PendingRequest, const std::string&) override {
    }
    void record_receipt(const std::string&, const std::string&, const Json&) override {
    }
    void confirm_pending(const std::string&, const Json& value) override {
        receipt = value;
    }
    std::vector<PendingRequest> list_pending(std::size_t, const sync_core::Reserve&) override {
        throw std::logic_error("single receipt lookup must not copy the queue");
    }
    Json find_pending_receipt(const std::string& request_id, std::optional<std::string_view> epoch,
                              std::size_t base_bytes, const sync_core::Reserve& reserve) override {
        const bool found = !removed && request_id == id && (!epoch || *epoch == receipt_epoch);
        const auto& value = found ? receipt : null_receipt_;
        reserve(base_bytes + sync_budget::json_bytes(value));
        return value;
    }
    void remove_pending(const std::string& request_id) override {
        removed = request_id == id;
    }
    std::string media_path(const std::string&, const std::string&) override {
        return {};
    }
    std::string publish_media(sync_core::MediaWrite) override {
        return {};
    }
    MediaCacheStats cache_stats() override {
        return {};
    }
    void prune_cache(const std::string&) override {
    }
    void evict() override {
    }

  private:
    Json null_receipt_ = nullptr;
};
TEST(SyncCore, ReceiptLookupAndCancellationUseSingleRecordAndSerialOrdering) {
    auto session = std::make_shared<auth_session::State>();
    auto auth = std::make_shared<auth_session::TestAuth>("http://127.0.0.1:1", session);
    auth->select("account");
    EventBus events;
    auto store = std::make_unique<ReceiptStore>();
    sync_core::SyncService sync(auth, events, session, std::move(store));
    IPendingCancellation& pending = sync;
    EXPECT_TRUE(pending.find_pending_receipt("missing", "previous").get().is_null());
    EXPECT_TRUE(pending.find_pending_receipt("request", "current").get().is_null());
    EXPECT_TRUE(pending.find_pending_receipt("request", "").get().is_null());
    EXPECT_EQ(pending.find_pending_receipt("request", "previous").get(), Json({{"ok", true}}));
    EXPECT_EQ(pending.cancel_unconfirmed("request").get(), Json({{"ok", true}}));
    const Json receipt{{"ok", true}, {"index", 2}};
    auto confirmation = sync.confirm_pending("request", receipt);
    auto lookup = pending.find_pending_receipt("request", "previous");
    confirmation.get();
    EXPECT_EQ(lookup.get(), receipt);
    sync.confirm_pending("request", nullptr).get();
    EXPECT_TRUE(pending.cancel_unconfirmed("request").get().is_null());
    sync.confirm_pending("request", receipt).get();
    EXPECT_TRUE(pending.find_pending_receipt("request", "previous").get().is_null());
}
TEST(SyncCore, ReceiptLookupRejectsExpiredIdentityAndStoppedService) {
    auto session = std::make_shared<auth_session::State>();
    auto auth = std::make_shared<auth_session::TestAuth>("http://127.0.0.1:1", session);
    auth->select("account");
    EventBus events;
    sync_core::SyncService sync(auth, events, session, std::make_unique<ReceiptStore>());
    std::future<Json> lookup;
    {
        std::unique_lock lock(session->mutex);
        lookup = sync.find_pending_receipt("request", "previous");
        ++session->generation;
    }
    EXPECT_THROW(lookup.get(), std::runtime_error);
    auth->logout();
    EXPECT_THROW(sync.find_pending_receipt("request", "previous").get(), std::runtime_error);
    sync.stop();
    EXPECT_THROW(sync.find_pending_receipt("request", "previous"), std::runtime_error);
}
} // namespace
