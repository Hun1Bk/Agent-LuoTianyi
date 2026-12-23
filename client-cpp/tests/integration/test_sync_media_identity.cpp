/** Linux regression: deterministic FIFO/HTTP barriers, no external mock server or audio dependencies. */
#if AGENTLUO_TEST_SYNC_MEMORY
#include <agentluo/contracts/message.hpp>
#include <agentluo/contracts/media.hpp>
#include <agentluo/contracts/sync.hpp>
#include <agentluo/contracts/json.hpp>
#include <cstddef>
#include <future>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include "mod_sync_memory/store.hpp"
using agentluo::sync_core::memory::MemorySync;
#endif
#if AGENTLUO_TEST_SYNC_SQLITE
#include "mod_sync_sqlite/store.hpp"
using agentluo::sync_core::sqlite::SqliteSync;
using agentluo::sync_core::sqlite::Statement;
namespace agentluo::sync_core::sqlite {
struct StoreTestAccess {
    static void reject_commits(Store& store, bool reject) {
        sqlite3_commit_hook(store.database_, reject ? reject_commit : nullptr, nullptr);
    }
    struct MaintenanceCounts { std::size_t lookups{}, vacuums{}; };
    static void trace_maintenance(Store& store, MaintenanceCounts* counts) {
        sqlite3_trace_v2(store.database_, counts ? SQLITE_TRACE_STMT : 0, trace, counts);
    }
  private:
    static int trace(unsigned, void* context, void*, void* sql) {
        auto& counts = *static_cast<MaintenanceCounts*>(context);
        const std::string_view text(static_cast<const char*>(sql));
        if (text.starts_with("SELECT DISTINCT path FROM media WHERE path IN") ||
            text.starts_with("SELECT 1 FROM media WHERE path="))
            ++counts.lookups;
        if (text == "VACUUM")
            ++counts.vacuums;
        return 0;
    }
    static int reject_commit(void*) { return 1; }
};
}
#endif
#include "auth/test_auth.hpp"
#include <gtest/gtest.h>
#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <thread>

namespace {
using namespace agentluo;
using namespace std::chrono_literals;

class MediaServer {
    int listener_{-1};
    std::thread worker_;
    std::atomic<bool> stopped_{};
    std::mutex mutex_;
    std::condition_variable changed_;
    std::string gated_path_;
    bool entered_{}, released_{};
    std::string url_;
    std::atomic<std::size_t> history_requests_{}, account_b_requests_{};
    struct Reply {
        std::string expected;
        Json body;
        bool conflict;
    };
    std::deque<Reply> scripted_;

    static bool send_all(int client, std::string_view bytes) {
        while (!bytes.empty()) {
            const auto count = ::send(client, bytes.data(), bytes.size(), MSG_NOSIGNAL);
            if (count <= 0)
                return false;
            bytes.remove_prefix(static_cast<std::size_t>(count));
        }
        return true;
    }
    void barrier(const std::string& path) {
        std::unique_lock lock(mutex_);
        if (gated_path_ != path)
            return;
        gated_path_.clear();
        entered_ = true;
        changed_.notify_all();
        changed_.wait_for(lock, 10s, [&] { return released_ || stopped_; });
    }
    void serve(int client) {
        timeval timeout{2, 0};
        ::setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        std::string request;
        char buffer[4096];
        std::size_t header_end = std::string::npos;
        std::size_t body_bytes{};
        while (request.size() < 64 * 1024) {
            const auto count = ::recv(client, buffer, sizeof(buffer), 0);
            if (count <= 0)
                return;
            request.append(buffer, static_cast<std::size_t>(count));
            if (header_end == std::string::npos) {
                header_end = request.find("\r\n\r\n");
                if (header_end == std::string::npos)
                    continue;
                const auto length = request.find("Content-Length:");
                if (length != std::string::npos && length < header_end)
                    body_bytes = std::stoul(request.substr(length + 15));
            }
            if (request.size() >= header_end + 4 + body_bytes)
                break;
        }
        const bool account_b = request.find("Bearer message-account-b") != std::string::npos;
        if (account_b)
            ++account_b_requests_;
        std::string body;
        std::optional<Reply> reply;
        {
            std::lock_guard lock(mutex_);
            if (!scripted_.empty()) {
                reply = std::move(scripted_.front());
                scripted_.pop_front();
            }
        }
        if (reply) {
            EXPECT_NE(request.find(reply->expected), std::string::npos) << request.substr(0, request.find("\r\n"));
            body = reply->body.dump();
        } else if (request.starts_with("GET /history/state")) {
            ++history_requests_;
            barrier("history");
            body = Json{{"user_id", account_b ? "account-b" : "account-a"},
                        {"character_id", "luotianyi"}, {"history_epoch", "epoch"}, {"latest_index", 1}}.dump();
        } else if (request.starts_with("GET /history?")) {
            barrier("page");
            body = Json{{"history_epoch", "epoch"}, {"items", Json::array()},
                        {"covered_range", {{"after_index", 0}, {"through_index", 1}, {"complete", true}}}}.dump();
        } else if (request.starts_with("POST /media/status")) {
            auto query = Json::parse(request.substr(header_end + 4));
            query["items"][0]["available"] = true;
            body = query.dump();
        } else if (request.starts_with("GET /media/messages/")) {
            if (!send_all(client, "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: 8\r\n"
                                  "Connection: close\r\n\r\nABCD"))
                return;
            barrier("download");
            send_all(client, "EFGH");
            return;
        } else
            body = "{}";
        const std::string status = reply && reply->conflict ? "409 Conflict" : "200 OK";
        send_all(client, "HTTP/1.1 " + status + "\r\nContent-Type: application/json\r\nContent-Length: " +
                         std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
    }

  public:
    MediaServer() {
        listener_ = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (listener_ < 0)
            throw std::runtime_error("test socket failed");
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t size = sizeof(address);
        if (::bind(listener_, reinterpret_cast<sockaddr*>(&address), size) != 0 ||
            ::listen(listener_, 8) != 0 ||
            ::getsockname(listener_, reinterpret_cast<sockaddr*>(&address), &size) != 0) {
            ::close(listener_);
            throw std::runtime_error("test server bind failed");
        }
        url_ = "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port));
        worker_ = std::thread([this] {
            while (!stopped_) {
                pollfd descriptor{listener_, POLLIN, 0};
                if (::poll(&descriptor, 1, 50) <= 0)
                    continue;
                const int client = ::accept4(listener_, nullptr, nullptr, SOCK_CLOEXEC);
                if (client < 0)
                    continue;
                try { serve(client); } catch (...) { /* The client future reports any failed response. */ }
                ::close(client);
            }
        });
    }
    ~MediaServer() {
        stopped_ = true;
        release();
        worker_.join();
        ::close(listener_);
    }
    const std::string& url() const { return url_; }
    void respond(std::string expected, Json body, bool conflict = false) {
        std::lock_guard lock(mutex_);
        scripted_.push_back({std::move(expected), std::move(body), conflict});
    }
    std::size_t history_requests() const { return history_requests_.load(); }
    std::size_t account_b_requests() const { return account_b_requests_.load(); }
    void arm(std::string path) {
        std::lock_guard lock(mutex_);
        gated_path_ = std::move(path);
        entered_ = released_ = false;
    }
    bool entered() {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, 2s, [&] { return entered_; });
    }
    void release() {
        std::lock_guard lock(mutex_);
        released_ = true;
        changed_.notify_all();
    }
};

struct ReleaseOnExit {
    MediaServer& server;
    ~ReleaseOnExit() { server.release(); }
};

// A nonempty directory makes file removal fail even when the test runs as root.
class BlockedMediaRemoval {
    std::filesystem::path path_, backup_;
  public:
    explicit BlockedMediaRemoval(std::filesystem::path path)
        : path_(std::move(path)), backup_(path_.string() + ".backup") {
        std::filesystem::rename(path_, backup_);
        try {
            std::filesystem::create_directory(path_);
            storage::atomic_write(path_ / "keep", "injected removal failure");
        } catch (...) {
            std::error_code error;
            std::filesystem::remove(path_, error);
            std::filesystem::rename(backup_, path_, error);
            throw;
        }
    }
    ~BlockedMediaRemoval() {
        std::error_code error;
        std::filesystem::remove(path_ / "keep", error);
        std::filesystem::remove(path_, error);
        std::filesystem::rename(backup_, path_, error);
    }
};

class SyncMediaIdentity : public ::testing::TestWithParam<std::string> {
  protected:
    MediaServer server;
    EventBus events;
    std::shared_ptr<auth_session::State> session = std::make_shared<auth_session::State>();
    std::shared_ptr<auth_session::TestAuth> auth;
    std::filesystem::path root;
    std::unique_ptr<ISyncService> sync;

    void SetUp() override {
        auto pattern = (std::filesystem::temp_directory_path() / "agentluo-sync-identity-XXXXXX").string();
        const auto* directory = ::mkdtemp(pattern.data());
        ASSERT_NE(directory, nullptr);
        root = directory;
        auth = std::make_shared<auth_session::TestAuth>(server.url(), session);
        auth->select("account-a");
        for (const auto* user : {"account-a", "account-b"})
            storage::atomic_write(root / (sync_core::AccountScope{server.url(), user, "luotianyi"}.key() + ".identity"), user);
        const Json config{{"data_dir", root.string()}, {"cache_dir", root.string()},
                          {"max_media_mib", 16}, {"limit_mib", 64}, {"timeout_ms", 5000}};
#if AGENTLUO_TEST_SYNC_MEMORY
        if (GetParam() == "memory")
            sync = std::make_unique<MemorySync>(auth, events, config, session);
#endif
#if AGENTLUO_TEST_SYNC_SQLITE
        if (GetParam() == "sqlite")
            sync = std::make_unique<SqliteSync>(auth, events, config, session);
#endif
        ASSERT_NE(sync, nullptr);
    }
    void TearDown() override {
        server.release();
        sync.reset();
        if (!root.empty() && root.parent_path() == std::filesystem::temp_directory_path() &&
            root.filename().string().starts_with("agentluo-sync-identity-"))
            std::filesystem::remove_all(root);
    }
    void seed() {
        ChatMessageItem item;
        item.uuid = "seed";
        item.role = "assistant";
        item.chat_index = 1;
        sync->apply_committed_message("epoch", 1, item).get();
    }
    template <class T> void identity_failure(std::future<T>& future) {
        ASSERT_EQ(future.wait_for(3s), std::future_status::ready);
        try {
            future.get();
            FAIL() << "stale sync task succeeded";
        } catch (const std::runtime_error& error) {
            EXPECT_NE(std::string(error.what()).find("authentication identity changed"), std::string::npos)
                << error.what();
        }
    }
    void switch_without_blocking(const std::string& user, bool back_to_a = false) {
        auto switched = std::async(std::launch::async, [&] {
            auth->select(user);
            if (back_to_a)
                auth->select("account-a");
        });
        const auto status = switched.wait_for(1s);
        if (status != std::future_status::ready)
            server.release(); // Avoid deadlocking teardown if the implementation holds a barrier over HTTP.
        EXPECT_EQ(status, std::future_status::ready) << "account switch waited for blocked HTTP";
        switched.get();
    }
    std::size_t temporary_files() const {
        std::size_t count{};
        for (const auto& item : std::filesystem::recursive_directory_iterator(root))
            if (item.path().filename().string().find(".tmp.") != std::string::npos)
                ++count;
        return count;
    }
    void no_media() {
        EXPECT_EQ(temporary_files(), 0u);
        for (const auto& item : std::filesystem::recursive_directory_iterator(root)) {
            if (!item.is_regular_file())
                continue;
            EXPECT_NE(item.path().extension(), ".png") << item.path();
#if AGENTLUO_TEST_SYNC_SQLITE
            if (item.path().filename() == "cache.db") {
                sqlite3* database{};
                ASSERT_EQ(sqlite3_open_v2(item.path().c_str(), &database, SQLITE_OPEN_READONLY, nullptr), SQLITE_OK);
                {
                    Statement statement(database, "SELECT COUNT(*) FROM media");
                    ASSERT_TRUE(statement.step());
                    EXPECT_EQ(statement.number(0), 0);
                }
                sqlite3_close(database);
            }
#endif
        }
        const auto stats = sync->cache_stats().get();
        EXPECT_EQ(stats.image.files + stats.user_audio.files + stats.assistant_tts.files, 0u);
        EXPECT_TRUE(sync->get_media_path("old-media", "image").get().empty());
    }
    void protected_capacity_full(std::size_t count, std::size_t bytes, std::size_t incoming_bytes) {
        seed();
        std::vector<std::string> paths;
        for (std::size_t i = 0; i < count; ++i) {
            const auto path = sync->store_media(
                "protected-" + std::to_string(i), "assistant_tts",
                std::vector<std::byte>(bytes, std::byte{42}), "wav").get();
            ASSERT_FALSE(path.empty());
            paths.push_back(path);
        }
        EXPECT_NO_THROW(sync->prune_cache("all").get());
        EXPECT_EQ(sync->cache_stats().get().assistant_tts.files, count);
        EXPECT_NO_THROW({
            const auto path = sync->store_media(
                "optional-image", "image", std::vector<std::byte>(incoming_bytes), "png").get();
            EXPECT_TRUE(path.empty());
        });
        EXPECT_THROW(sync->store_media(
                         "rejected-tts", "assistant_tts", std::vector<std::byte>(incoming_bytes), "wav").get(),
                     std::length_error);
        EXPECT_TRUE(sync->get_media_path("optional-image", "image").get().empty());
        EXPECT_TRUE(sync->get_media_path("rejected-tts", "assistant_tts").get().empty());
        EXPECT_NO_THROW(sync->prune_cache("all").get());
        const auto stats = sync->cache_stats().get();
        EXPECT_EQ(stats.image.files + stats.user_audio.files, 0u);
        EXPECT_EQ(stats.assistant_tts.files, count);
        EXPECT_EQ(stats.assistant_tts.bytes, count * bytes);
        EXPECT_LE(stats.total_bytes, stats.quota_mib * 1024u * 1024u);
        EXPECT_EQ(temporary_files(), 0u);
        for (std::size_t i = 0; i < paths.size(); ++i) {
            SCOPED_TRACE(i);
            EXPECT_EQ(sync->get_media_path("protected-" + std::to_string(i), "assistant_tts").get(), paths[i]);
            ASSERT_TRUE(std::filesystem::is_regular_file(paths[i]));
            EXPECT_EQ(storage::read(paths[i]), std::string(bytes, '*'));
        }
    }
    void queued_switch(bool back_to_a) {
        seed();
        server.arm("history");
        ReleaseOnExit release{server};
        auto blocker = sync->synchronize();
        ASSERT_TRUE(server.entered());
        // 6 MiB exceeds half of the executor budget: a second admission proves the failed lease was released.
        auto old = sync->store_media("old-media", "image", std::vector<std::byte>(6 * 1024 * 1024), "png");
        auto lookup = sync->get_media_path("old-media", "image");
        auto download = sync->fetch_media_if_needed("old-media", "image");
        switch_without_blocking("account-b", back_to_a);
        server.release();
        identity_failure(blocker);
        ASSERT_EQ(old.wait_for(3s), std::future_status::ready);
        identity_failure(lookup);
        identity_failure(download);
        no_media();
        seed();
        // Keep the failed old future alive until after fresh admission.
        const auto fresh = sync->store_media("fresh", "image", std::vector<std::byte>(6 * 1024 * 1024), "png").get();
        EXPECT_FALSE(fresh.empty());
        EXPECT_TRUE(std::filesystem::is_regular_file(fresh));
        identity_failure(old);
    }
    void queued_account_operations(bool back_to_a) {
        seed();
        sync->put_pending({"keep", "epoch", {{"type", "user_text"}}, nullptr}).get();
        server.arm("history");
        ReleaseOnExit release{server};
        auto blocker = sync->synchronize();
        ASSERT_TRUE(server.entered());
        const auto requests = server.history_requests();
        std::vector<std::future<void>> writes;
        std::future<Json> state;
        std::future<HistoryPage> page;
        std::future<std::vector<ChatMessageItem>> cached;
        std::future<std::vector<PendingRequest>> pending;
        std::future<MediaCacheStats> stats;
        // Match chat::sync_for: submit under the short identity barrier, wait outside it.
        {
            std::lock_guard lock(session->mutex);
            state = sync->synchronize();
            page = sync->fetch_page(1, 1);
            cached = sync->cached_history(0, 10);
            ChatMessageItem item;
            item.uuid = "stale-commit";
            item.role = "assistant";
            item.chat_index = 2;
            writes.push_back(sync->apply_committed_message("epoch", 2, std::move(item)));
            writes.push_back(sync->put_pending({"stale-put", "epoch", {{"type", "user_text"}}, nullptr}));
            writes.push_back(sync->confirm_pending("keep", {{"ok", true}}));
            pending = sync->list_pending();
            writes.push_back(sync->remove_pending("keep"));
            stats = sync->cache_stats();
            writes.push_back(sync->set_cache_quota_mib(0));
            writes.push_back(sync->prune_cache("all"));
        }
        switch_without_blocking("account-b", back_to_a);
        server.release();
        identity_failure(blocker);
        identity_failure(state);
        identity_failure(page);
        identity_failure(cached);
        identity_failure(pending);
        identity_failure(stats);
        for (auto& write : writes)
            identity_failure(write);
        EXPECT_EQ(server.history_requests(), requests);
        EXPECT_EQ(server.account_b_requests(), 0u);
        // A stale worker must never open/create B's scope or mutate A after A-B-A.
        if (!back_to_a) {
            EXPECT_TRUE(sync->list_pending().get().empty());
            EXPECT_TRUE(sync->cached_history(0, 10).get().empty());
            EXPECT_GT(sync->cache_stats().get().quota_mib, 0u);
            auth->select("account-a");
        }
        const auto remaining = sync->list_pending().get();
        if (GetParam() == "sqlite" || back_to_a) {
            ASSERT_EQ(remaining.size(), 1u);
            EXPECT_EQ(remaining.front().request_id, "keep");
            EXPECT_TRUE(remaining.front().receipt.is_null());
            const auto items = sync->cached_history(0, 10).get();
            ASSERT_EQ(items.size(), 1u);
            EXPECT_EQ(items.front().uuid, "seed");
        }
        EXPECT_GT(sync->cache_stats().get().quota_mib, 0u);
    }
};

TEST_P(SyncMediaIdentity, QueuedStoreRejectsAccountSwitchAndReleasesBudget) { queued_switch(false); }
TEST_P(SyncMediaIdentity, QueuedStoreRejectsSameUserWithOldGeneration) { queued_switch(true); }
TEST_P(SyncMediaIdentity, QueuedAccountOperationsRejectSwitchBeforeSideEffects) {
    queued_account_operations(false);
}
TEST_P(SyncMediaIdentity, QueuedAccountOperationsRejectSameUserWithOldGeneration) {
    queued_account_operations(true);
}

TEST_P(SyncMediaIdentity, HistoryPageRejectsSwitchBeforeCommittingCoverage) {
    sync->synchronize().get();
    server.arm("page");
    ReleaseOnExit release{server};
    auto page = sync->fetch_page(1, 1);
    ASSERT_TRUE(server.entered());
    switch_without_blocking("account-b", true);
    server.release();
    identity_failure(page);
    // A fresh request must still download the uncovered page.
    server.arm("page");
    auto fresh = sync->fetch_page(1, 1);
    ASSERT_TRUE(server.entered());
    server.release();
    EXPECT_NO_THROW(fresh.get());
    EXPECT_EQ(server.account_b_requests(), 0u);
}

TEST_P(SyncMediaIdentity, LoggedOutAccountOperationsFailThroughFuturesWithoutCreatingCache) {
    auth->logout();
    std::future<Json> state;
    std::future<std::vector<PendingRequest>> pending;
    std::future<void> put;
    std::future<std::string> media;
    EXPECT_NO_THROW(state = sync->synchronize());
    EXPECT_NO_THROW(pending = sync->list_pending());
    EXPECT_NO_THROW(put = sync->put_pending({"pending", "epoch", {{"type", "user_text"}}, nullptr}));
    EXPECT_NO_THROW(media = sync->store_media("unused", "invalid", {}, "png"));
    ASSERT_TRUE(state.valid());
    ASSERT_TRUE(pending.valid());
    ASSERT_TRUE(put.valid());
    ASSERT_TRUE(media.valid());
    EXPECT_THROW(state.get(), std::runtime_error);
    EXPECT_THROW(pending.get(), std::runtime_error);
    EXPECT_THROW(put.get(), std::runtime_error);
    EXPECT_THROW(media.get(), std::runtime_error);
    EXPECT_EQ(server.history_requests(), 0u);
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
        EXPECT_NE(entry.path().filename(), "cache.db");
}

TEST_P(SyncMediaIdentity, StoreRejectsAccountSwitchWhileDiscoveringEpoch) {
    const auto identity = root / (sync_core::AccountScope{server.url(), "account-a", "luotianyi"}.key() + ".identity");
    std::filesystem::remove(identity);
    server.arm("history");
    ReleaseOnExit release{server};
    auto old = sync->store_media("old-media", "image", std::vector<std::byte>(256), "png");
    ASSERT_TRUE(server.entered());
    switch_without_blocking("account-b");
    server.release();
    identity_failure(old);
    EXPECT_FALSE(std::filesystem::exists(identity));
    no_media();
}

TEST_P(SyncMediaIdentity, QueuedStoreRejectsLogout) {
    seed();
    server.arm("history");
    ReleaseOnExit release{server};
    auto blocker = sync->synchronize();
    ASSERT_TRUE(server.entered());
    auto old = sync->store_media("old-media", "image", std::vector<std::byte>(256), "png");
    switch_without_blocking("");
    server.release();
    identity_failure(blocker);
    identity_failure(old);
    auth->select("account-b");
    no_media();
}

TEST_P(SyncMediaIdentity, DownloadRejectsSwitchAndRemovesAtomicTemporaryFile) {
    seed();
    server.arm("download");
    ReleaseOnExit release{server};
    auto old = sync->fetch_media_if_needed("old-media", "image");
    ASSERT_TRUE(server.entered());
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (!temporary_files() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(1ms);
    ASSERT_EQ(temporary_files(), 1u); // Prove that cleanup, rather than an early rejection, is exercised.
    switch_without_blocking("account-b");
    server.release();
    identity_failure(old);
    no_media();
}

TEST_P(SyncMediaIdentity, DownloadCanCommitNormally) {
    seed();
    const auto path = sync->fetch_media_if_needed("normal", "image").get();
    ASSERT_FALSE(path.empty());
    EXPECT_EQ(storage::read(path), "ABCDEFGH");
    EXPECT_EQ(temporary_files(), 0u);
    EXPECT_EQ(sync->cache_stats().get().image.files, 1u);
}

#if AGENTLUO_TEST_SYNC_MEMORY
TEST_P(SyncMediaIdentity, MemoryFailedEvictionDoesNotPublishOrExceedQuota) {
    if (GetParam() != "memory")
        GTEST_SKIP();
    seed();
    sync->set_cache_quota_mib(1).get();
    constexpr std::size_t bytes = 600000;
    const auto old = sync->store_media(
        "retained-image", "image", std::vector<std::byte>(bytes, std::byte{42}), "png").get();
    ASSERT_FALSE(old.empty());
    {
        BlockedMediaRemoval blocked(old);
        EXPECT_THROW(sync->store_media(
                         "failed-image", "image", std::vector<std::byte>(bytes), "png").get(),
                     std::runtime_error);
        EXPECT_TRUE(sync->get_media_path("failed-image", "image").get().empty());
        const auto stats = sync->cache_stats().get();
        EXPECT_EQ(stats.image.files, 1u);
        EXPECT_EQ(stats.image.bytes, bytes);
        EXPECT_LE(stats.total_bytes, 1024u * 1024u);
        EXPECT_EQ(temporary_files(), 0u);
    }
    EXPECT_EQ(sync->get_media_path("retained-image", "image").get(), old);
    EXPECT_EQ(storage::read(old), std::string(bytes, '*'));
}
#endif

TEST_P(SyncMediaIdentity, ProtectedMediaFileLimitRejectsTtsAndDeclinesImage) {
    // The default max_media_files limit is 128 for both backends.
    protected_capacity_full(128, 1, 1);
}

TEST_P(SyncMediaIdentity, ProtectedMediaByteQuotaRejectsTtsAndDeclinesImage) {
    sync->set_cache_quota_mib(1).get();
    protected_capacity_full(1, 600000, 600000);
}

#if AGENTLUO_TEST_SYNC_SQLITE
// A file at the directory path fails deterministically even when tests run as root.
class UnavailableMediaDirectory {
    std::filesystem::path path_, backup_;
  public:
    explicit UnavailableMediaDirectory(std::filesystem::path path)
        : path_(std::move(path)), backup_(path_.string() + ".unavailable") {
        std::filesystem::rename(path_, backup_);
        try {
            storage::atomic_write(path_, "injected unavailable media directory");
        } catch (...) {
            std::filesystem::rename(backup_, path_);
            throw;
        }
    }
    ~UnavailableMediaDirectory() {
        std::error_code error;
        std::filesystem::remove(path_, error);
        std::filesystem::rename(backup_, path_, error);
    }
};

TEST_P(SyncMediaIdentity, SqliteHistoryCommitAndReadSurviveMaintenanceFailure) {
    if (GetParam() != "sqlite")
        GTEST_SKIP();
    seed();
    const auto account = root / sync_core::AccountScope{server.url(), "account-a", "luotianyi"}.key();
    {
        UnavailableMediaDirectory unavailable(account / "media");
        ChatMessageItem item;
        item.uuid = "durable-history";
        item.role = "assistant";
        item.chat_index = 2;
        EXPECT_NO_THROW(sync->apply_committed_message("epoch", 2, item).get());
        EXPECT_NO_THROW(sync->fetch_page(2, 1).get());
    }
    sync.reset();
    sync = std::make_unique<SqliteSync>(auth, events,
        Json{{"data_dir", root.string()}, {"cache_dir", root.string()}, {"limit_mib", 64}}, session);
    const auto rows = sync->cached_history(0, 10).get();
    ASSERT_EQ(rows.size(), 2u);
    EXPECT_EQ(rows.back().uuid, "durable-history");
}

TEST_P(SyncMediaIdentity, SqliteMediaPublicationSurvivesMaintenanceFailure) {
    if (GetParam() != "sqlite")
        GTEST_SKIP();
    seed();
    const auto media = root / sync_core::AccountScope{server.url(), "account-a", "luotianyi"}.key() / "media";
    // A symlink loop makes directory entry inspection fail after publication.
    std::filesystem::create_symlink("loop", media / "loop");
    const auto path = sync->store_media("durable-media", "image", {std::byte{7}}, "png").get();
    ASSERT_FALSE(path.empty());
    EXPECT_EQ(storage::read(path), std::string(1, '\7'));
    EXPECT_THROW(sync->set_cache_quota_mib(64).get(), std::filesystem::filesystem_error);
    std::filesystem::remove(media / "loop");
    EXPECT_EQ(sync->get_media_path("durable-media", "image").get(), path);
    EXPECT_NO_THROW(sync->set_cache_quota_mib(64).get());
}

TEST_P(SyncMediaIdentity, SqliteOrphanLookupsAreBatchedAndIdleMaintenanceDoesNotVacuum) {
    if (GetParam() != "sqlite")
        GTEST_SKIP();
    using namespace sync_core::sqlite;
    Store store(Json{{"data_dir", root.string()}, {"cache_dir", root.string()}});
    store.open_account({server.url(), "account-a", "luotianyi"}, [] { return "account-a"; });
    store.set_epoch("epoch", 1);
    const auto aged = std::filesystem::file_time_type::clock::now() - 48h;
    for (int i = 0; i < 300; ++i) {
        const auto path = store.media_root_ / ("orphan-" + std::to_string(i));
        storage::atomic_write(path, "x");
        std::filesystem::last_write_time(path, aged);
    }
    const auto recent = store.media_root_ / "recent";
    storage::atomic_write(recent, "keep");
    StoreTestAccess::MaintenanceCounts counts;
    StoreTestAccess::trace_maintenance(store, &counts);
    EXPECT_NO_THROW(store.evict());
    StoreTestAccess::trace_maintenance(store, nullptr);
    EXPECT_EQ(counts.lookups, 3u);
    EXPECT_EQ(counts.vacuums, 0u);
    EXPECT_TRUE(std::filesystem::exists(recent));
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(store.media_root_),
                            std::filesystem::directory_iterator{}), 1);
}

TEST_P(SyncMediaIdentity, SqlitePendingCommitSurvivesMaintenanceFailureAndReopen) {
    if (GetParam() != "sqlite")
        GTEST_SKIP();
    seed();
    const auto account = root / sync_core::AccountScope{server.url(), "account-a", "luotianyi"}.key();
    const auto orphan = account / "media" / "expired-orphan.png";
    storage::atomic_write(orphan, "orphan");
    std::filesystem::last_write_time(orphan, std::filesystem::file_time_type::clock::now() - 48h);
    const PendingRequest request{"durable-pending", "epoch", {{"type", "user_text"}, {"text", "hello"}}, nullptr};
    {
        UnavailableMediaDirectory unavailable(account / "media");
        // Explicit maintenance still exposes the filesystem failure.
        EXPECT_THROW(sync->set_cache_quota_mib(64).get(), std::filesystem::filesystem_error);
        EXPECT_NO_THROW(sync->put_pending(request).get());
        EXPECT_NO_THROW(sync->put_pending(request).get());
        const auto rows = sync->list_pending().get();
        ASSERT_EQ(rows.size(), 1u);
        EXPECT_EQ(rows.front().body, request.body);
        EXPECT_TRUE(rows.front().receipt.is_null());
    }
    sync.reset();
    sync = std::make_unique<SqliteSync>(auth, events,
        Json{{"data_dir", root.string()}, {"cache_dir", root.string()}, {"limit_mib", 64}}, session);
    const auto recovered = sync->list_pending().get();
    ASSERT_EQ(recovered.size(), 1u);
    EXPECT_EQ(recovered.front().request_id, request.request_id);
    EXPECT_EQ(recovered.front().body, request.body);
    EXPECT_TRUE(recovered.front().receipt.is_null());
    EXPECT_TRUE(std::filesystem::exists(orphan));
    EXPECT_NO_THROW(sync->confirm_pending("missing-request", {{"ok", true}}).get());
    EXPECT_FALSE(std::filesystem::exists(orphan));
    EXPECT_NO_THROW(sync->set_cache_quota_mib(64).get());
}

TEST_P(SyncMediaIdentity, SqliteConfirmationSurvivesMaintenanceFailureAndReopen) {
    if (GetParam() != "sqlite")
        GTEST_SKIP();
    seed();
    const PendingRequest request{"durable-receipt", "epoch", {{"text", "hello"}}, nullptr};
    const Json receipt{{"index", 2}, {"message_uuid", "confirmed"}};
    sync->put_pending(request).get();
    const auto account = root / sync_core::AccountScope{server.url(), "account-a", "luotianyi"}.key();
    {
        UnavailableMediaDirectory unavailable(account / "media");
        EXPECT_NO_THROW(sync->confirm_pending(request.request_id, receipt).get());
        EXPECT_NO_THROW(sync->confirm_pending(request.request_id, {{"index", 999}}).get());
    }
    sync.reset();
    sync = std::make_unique<SqliteSync>(auth, events,
        Json{{"data_dir", root.string()}, {"cache_dir", root.string()}, {"limit_mib", 64}}, session);
    const auto recovered = sync->list_pending().get();
    ASSERT_EQ(recovered.size(), 1u);
    EXPECT_EQ(recovered.front().request_id, request.request_id);
    EXPECT_TRUE(recovered.front().body.is_null());
    EXPECT_EQ(recovered.front().receipt, receipt);
    EXPECT_NO_THROW(sync->put_pending(request).get());
    EXPECT_EQ(sync->list_pending().get().size(), 1u);
    EXPECT_NO_THROW(sync->set_cache_quota_mib(64).get());
}

TEST_P(SyncMediaIdentity, SqliteActualCommitFailurePropagatesAndRollsBack) {
    if (GetParam() != "sqlite")
        GTEST_SKIP();
    using namespace sync_core::sqlite;
    Store store(Json{{"data_dir", root.string()}, {"cache_dir", root.string()}});
    store.open_account({server.url(), "account-a", "luotianyi"}, [] { return "account-a"; });
    store.set_epoch("epoch", 1);
    const PendingRequest request{"rejected-commit", "epoch", {{"text", "hello"}}, nullptr};
    const auto semantics = sync_budget::semantics_hash(request.body);
    const auto rows = [&] { return store.list_pending(0, [](std::size_t) {}); };
    StoreTestAccess::reject_commits(store, true);
    EXPECT_THROW(store.save_pending(request, semantics), std::runtime_error);
    StoreTestAccess::reject_commits(store, false);
    EXPECT_TRUE(rows().empty());
    EXPECT_NO_THROW(store.save_pending(request, semantics));
    StoreTestAccess::reject_commits(store, true);
    EXPECT_THROW(store.confirm_pending(request.request_id, {{"ok", true}}), std::runtime_error);
    StoreTestAccess::reject_commits(store, false);
    ASSERT_EQ(rows().size(), 1u);
    EXPECT_EQ(rows().front().body, request.body);
    EXPECT_TRUE(rows().front().receipt.is_null());
    EXPECT_NO_THROW(store.confirm_pending(request.request_id, {{"ok", true}}));
    EXPECT_TRUE(rows().front().body.is_null());
    EXPECT_EQ(rows().front().receipt, Json({{"ok", true}}));
}

TEST_P(SyncMediaIdentity, SqliteFailedMediaReplacementPreservesRegisteredFile) {
    if (GetParam() != "sqlite")
        GTEST_SKIP();
    seed();
    const auto first = sync->store_media(
        "replace-me", "image", {std::byte{0x6f}, std::byte{0x6c}, std::byte{0x64}}, "png").get();
    ASSERT_FALSE(first.empty());
    const auto marker = first.find(".v.");
    ASSERT_NE(marker, std::string::npos);
    EXPECT_EQ(std::filesystem::path(first).extension(), ".png");
    const auto legacy_path = first.substr(0, marker) + std::filesystem::path(first).extension().string();
    storage::atomic_write(legacy_path, "old contents");

    const auto database_path =
        root / sync_core::AccountScope{server.url(), "account-a", "luotianyi"}.key() / "cache.db";
    sqlite3* database{};
    ASSERT_EQ(sqlite3_open_v2(database_path.c_str(), &database, SQLITE_OPEN_READWRITE, nullptr), SQLITE_OK);
    const auto update_path = "UPDATE media SET path='" + legacy_path +
                             "' WHERE uuid='replace-me' AND purpose='image'";
    ASSERT_EQ(sqlite3_exec(database, update_path.c_str(), nullptr, nullptr, nullptr), SQLITE_OK);
    ASSERT_EQ(sqlite3_exec(database,
                           "CREATE TRIGGER reject_media_update BEFORE UPDATE ON media BEGIN SELECT RAISE(ABORT,'injected media DB failure'); END",
                           nullptr, nullptr, nullptr), SQLITE_OK);
    sqlite3_close(database);

    EXPECT_THROW(sync->store_media(
                     "replace-me", "image", {std::byte{0x6e}, std::byte{0x65}, std::byte{0x77}}, "png").get(),
                 std::runtime_error);
    ASSERT_EQ(sqlite3_open_v2(database_path.c_str(), &database, SQLITE_OPEN_READWRITE, nullptr), SQLITE_OK);
    ASSERT_EQ(sqlite3_exec(database, "DROP TRIGGER reject_media_update", nullptr, nullptr, nullptr), SQLITE_OK);
    sqlite3_close(database);
    const auto retained = sync->get_media_path("replace-me", "image").get();
    EXPECT_EQ(retained, legacy_path);
    EXPECT_EQ(storage::read(retained), "old contents");
    EXPECT_TRUE(std::filesystem::exists(first));
    EXPECT_EQ(temporary_files(), 0u);
    const auto replacement = sync->store_media(
        "replace-me", "image", {std::byte{0x6e}, std::byte{0x65}, std::byte{0x77}}, "png").get();
    ASSERT_FALSE(replacement.empty());
    EXPECT_EQ(std::filesystem::path(replacement).extension(), ".png");
    EXPECT_EQ(storage::read(replacement), "new");
    EXPECT_EQ(storage::read(legacy_path), "old contents");
    EXPECT_EQ(sync->get_media_path("replace-me", "image").get(), replacement);
    EXPECT_EQ(temporary_files(), 0u);
}

TEST_P(SyncMediaIdentity, SqliteReplacementGraceStartsWhenOldFileIsReplaced) {
    if (GetParam() != "sqlite")
        GTEST_SKIP();
    seed();
    const auto old = sync->store_media("grace", "image", {std::byte{1}}, "png").get();
    ASSERT_FALSE(old.empty());
    const auto aged = std::filesystem::file_time_type::clock::now() - 48h;
    std::filesystem::last_write_time(old, aged);
    const auto replacement = sync->store_media("grace", "image", {std::byte{2}}, "png").get();
    ASSERT_FALSE(replacement.empty());
    EXPECT_NE(old, replacement);
    EXPECT_TRUE(std::filesystem::is_regular_file(old));
    EXPECT_GT(std::filesystem::last_write_time(old), aged + 24h);
    EXPECT_EQ(storage::read(old), std::string(1, '\1'));
    EXPECT_EQ(storage::read(replacement), std::string(1, '\2'));
    // Maintenance expires the old reference after its replacement grace.
    std::filesystem::last_write_time(old, aged);
    sync->set_cache_quota_mib(64).get();
    EXPECT_FALSE(std::filesystem::exists(old));
    EXPECT_EQ(sync->get_media_path("grace", "image").get(), replacement);
}

TEST_P(SyncMediaIdentity, SqliteQuotaReclaimsReplacedFilesBeforeRegisteredMedia) {
    if (GetParam() != "sqlite")
        GTEST_SKIP();
    seed();
    sync->set_cache_quota_mib(1).get();
    for (const auto& purpose : {"image", "assistant_tts"}) {
        std::string previous;
        const std::string extension = std::string(purpose) == "image" ? "png" : "wav";
        for (int version = 0; version < 6; ++version) {
            const auto value = static_cast<unsigned char>(version + 1);
            const auto path = sync->store_media(
                "quota-replacement", purpose, std::vector<std::byte>(600000, std::byte{value}), extension).get();
            ASSERT_FALSE(path.empty());
            EXPECT_EQ(std::filesystem::path(path).extension().string(), "." + extension);
            EXPECT_EQ(sync->get_media_path("quota-replacement", purpose).get(), path);
            EXPECT_EQ(storage::read(path), std::string(600000, static_cast<char>(value)));
            if (!previous.empty())
                EXPECT_FALSE(std::filesystem::exists(previous));
            const auto stats = sync->cache_stats().get();
            EXPECT_LE(stats.total_bytes, 1024u * 1024u);
            EXPECT_EQ(stats.image.files + stats.assistant_tts.files, 1u);
            EXPECT_EQ(temporary_files(), 0u);
            previous = path;
        }
    }
}
#endif

Json state_for(std::string epoch, int latest) {
    return {{"user_id", "account-a"}, {"character_id", "luotianyi"}, {"history_epoch", epoch}, {"latest_index", latest}};
}

TEST_P(SyncMediaIdentity, ValidatesEntireSparsePageBeforeCoverageOrPendingConfirmation) {
    server.respond("/history/state", state_for("epoch", 10));
    sync->synchronize().get();
    PendingRequest request{"lost-ack", "epoch", {{"type", "user_text"}, {"client_created_at_ms", 1},
                                                {"payload", {{"text", "hello"}, {"duration_ms", 123}}}}, nullptr};
    sync->put_pending(request).get();
    request.body["client_created_at_ms"] = 42;
    EXPECT_NO_THROW(sync->put_pending(request).get());
    Json page{{"history_epoch", "epoch"}, {"snapshot_latest_index", 10}, {"has_more", false}, {"next_boundary", nullptr},
              {"covered_range", {{"after_index", 0}, {"through_index", 10}}},
              {"items", Json::array({{{"uuid", "user"}, {"index", 5}, {"client_request_id", "lost-ack"},
                                      {"timestamp", "2024-02-29 00:00:00.123456"}},
                                     {{"uuid", "reply"}, {"index", 10}, {"client_request_id", nullptr},
                                      {"timestamp", "2023-02-29 00:00:00"}}})}};
    server.respond("through_index=10", page);
    EXPECT_THROW(sync->fetch_page(10, 2).get(), std::invalid_argument);
    EXPECT_TRUE(sync->cached_history(0, 2).get().empty());
    EXPECT_TRUE(sync->list_pending().get().at(0).receipt.is_null());
    page["items"][1]["timestamp"] = "2024-02-29T08:00:00.5+08:00";
    server.respond("through_index=10", page);
    const auto result = sync->fetch_page(10, 2).get();
    ASSERT_EQ(result.items.size(), 2u);
    EXPECT_DOUBLE_EQ(result.items[0].timestamp, 1709164800.123456);
    EXPECT_DOUBLE_EQ(result.items[1].timestamp, 1709164800.5);
    EXPECT_TRUE(result.items[1].client_msg_id.empty());
    EXPECT_TRUE(result.covered_range.at("complete"));
    EXPECT_FALSE(result.has_more);
    EXPECT_FALSE(sync->fetch_page(10, 2).get().has_more);
    EXPECT_TRUE(sync->fetch_page(10, 1).get().has_more);
    const auto pending = sync->list_pending().get().at(0);
    EXPECT_TRUE(pending.body.is_null());
    EXPECT_EQ(pending.receipt.at("message_uuid"), "user");
    EXPECT_EQ(pending.receipt.at("index"), 5);
    EXPECT_EQ(pending.receipt.at("history_epoch"), "epoch");
    request.body["client_created_at_ms"] = 999;
    EXPECT_NO_THROW(sync->put_pending(request).get());
    request.body["payload"]["text"] = "changed";
    EXPECT_THROW(sync->put_pending(request).get(), std::invalid_argument);
}

TEST_P(SyncMediaIdentity, LiveMessageReconcilesOnceAndRetainsTheFirstReceipt) {
    seed();
    sync->put_pending({"live", "epoch", {{"text", std::string(4096, 't')}}, nullptr}).get();
    ChatMessageItem item;
    item.chat_index = 2;
    item.uuid = "committed";
    item.client_msg_id = "live";
    sync->apply_committed_message("epoch", 2, item).get();
    sync->confirm_pending("live", {{"index", 999}}).get();
    const auto row = sync->list_pending().get().at(0);
    EXPECT_TRUE(row.body.is_null());
    EXPECT_EQ(row.receipt.at("index"), 2);
    EXPECT_EQ(row.receipt.at("message_uuid"), "committed");
    EXPECT_EQ(row.receipt.at("history_epoch"), "epoch");
    server.respond("/history/state", state_for("epoch", 1));
    EXPECT_THROW(sync->synchronize().get(), std::runtime_error);
    EXPECT_EQ(sync->cached_history(0, 2).get().size(), 2u);
}

TEST_P(SyncMediaIdentity, EpochConflictRelocatesLatestAndPreservesExplicitBoundary) {
    server.respond("/history/state", state_for("epoch", 1));
    sync->synchronize().get();
    sync->put_pending({"outdated", "epoch", {{"type", "user_text"}}, nullptr}).get();
    for (bool latest : {true, false}) {
        const int old_index = latest ? 1 : 4;
        const int expected = latest ? 4 : 2;
        const std::string epoch = latest ? "second" : "third";
        server.respond("/history/state", state_for(latest ? "epoch" : "second", old_index));
        server.respond("through_index=" + std::to_string(latest ? 1 : 2),
                       {{"detail", {{"code", "HISTORY_EPOCH_MISMATCH"}}}}, true);
        server.respond("/history/state", state_for(epoch, latest ? 4 : 9));
        server.respond("through_index=" + std::to_string(expected),
                       {{"history_epoch", epoch}, {"items", Json::array({{{"index", expected}, {"uuid", "fresh"},
                                                                        {"timestamp", 123.5}}})},
                        {"covered_range", {{"after_index", expected - 1}, {"through_index", expected}}},
                        {"has_more", true}, {"next_boundary", expected - 1}});
        sync->synchronize().get();
        const auto page = sync->fetch_page(latest ? std::nullopt : std::optional<std::int64_t>{2}, 1).get();
        EXPECT_EQ(page.history_epoch, epoch);
        ASSERT_EQ(page.items.size(), 1u);
        EXPECT_EQ(page.items[0].chat_index, expected);
        EXPECT_DOUBLE_EQ(page.items[0].timestamp, 123.5);
        EXPECT_TRUE(page.has_more);
        const auto stale = sync->list_pending().get().at(0);
        EXPECT_TRUE(stale.body.is_null());
        EXPECT_EQ(stale.receipt.at("status"), "stale_epoch");
    }
}

TEST_P(SyncMediaIdentity, RejectsForeignMediaStatusBeforeDownload) {
    seed();
    for (const auto& [uuid, purpose] : {std::pair{"other", "image"}, std::pair{"wanted", "user_audio"}}) {
        server.respond("/media/status", {{"history_epoch", "epoch"},
                       {"items", Json::array({{{"message_uuid", uuid}, {"purpose", purpose}, {"available", true}}})}});
        EXPECT_THROW(sync->fetch_media_if_needed("wanted", "image").get(), std::runtime_error);
    }
    no_media();
}

TEST_P(SyncMediaIdentity, ProtectedMediaCapacityIsScopedToCurrentAccount) {
    seed();
    sync->set_cache_quota_mib(1).get();
    const auto path = sync->store_media("tts", "assistant_tts", std::vector<std::byte>(600000), "wav").get();
    ASSERT_FALSE(path.empty());
    auth->select("account-b");
    seed();
    EXPECT_TRUE(sync->get_media_path("tts", "assistant_tts").get().empty());
    const auto stats = sync->cache_stats().get();
    EXPECT_EQ(stats.assistant_tts.files, 0u);
    EXPECT_EQ(stats.total_bytes, stats.database_bytes);
    EXPECT_FALSE(sync->store_media("tts", "assistant_tts", std::vector<std::byte>(600000), "wav").get().empty());
    auth->select("account-a");
    seed();
    EXPECT_EQ(sync->get_media_path("tts", "assistant_tts").get(), path);
}

INSTANTIATE_TEST_SUITE_P(Backends, SyncMediaIdentity, ::testing::Values(
#if AGENTLUO_TEST_SYNC_MEMORY
    "memory"
#if AGENTLUO_TEST_SYNC_SQLITE
    ,
#endif
#endif
#if AGENTLUO_TEST_SYNC_SQLITE
    "sqlite"
#endif
));
} // namespace
