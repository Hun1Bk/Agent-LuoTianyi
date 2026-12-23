#include <agentluo/contracts/message.hpp>
#include <agentluo/contracts/auth.hpp>
#include <agentluo/contracts/sync.hpp>
#include <agentluo/contracts/json.hpp>
#include <cstddef>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <mutex>
#include <vector>
#include <utility>
#include "store.hpp"
using namespace agentluo;
using sync_core::memory::MemorySync;
#include "regression_check.hpp"
#include <iostream>

namespace {
class TestAuth final : public IAuthService {
  public:
    std::optional<AuthTokens> tokens() const override {
        return AuthTokens{"login", "message", "account-a"};
    }
    std::string server_url() const override {
        return "http://127.0.0.1:1";
    }
    std::future<AuthTokens> login(std::string, std::string, std::string) override {
        throw std::logic_error("unused");
    }
    std::future<AuthTokens> auto_login(std::string, std::string) override {
        throw std::logic_error("unused");
    }
    std::shared_future<AuthTokens> refresh_message_token(std::string) override {
        throw std::logic_error("unused");
    }
    std::future<Json> register_account(Json) override {
        throw std::logic_error("unused");
    }
    std::future<Json> reset_account(Json) override {
        throw std::logic_error("unused");
    }
    std::future<Json> get_agreement_policy() override {
        throw std::logic_error("unused");
    }
    std::future<AgreementDocument> agreement() override {
        throw std::logic_error("unused");
    }
    std::future<void> accept_agreement(Json) override {
        throw std::logic_error("unused");
    }
    void logout() override {
        throw std::logic_error("unused");
    }
};

void seed(MemorySync& sync) {
    ChatMessageItem item;
    item.uuid = "seed";
    item.chat_index = 1;
    item.role = "assistant";
    sync.apply_committed_message("epoch", 1, item).get();
}

void expect_conflict(MemorySync& sync, PendingRequest request) {
    bool rejected = false;
    try {
        sync.put_pending(std::move(request)).get();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    REGRESSION_CHECK(rejected);
}
} // 匿名命名空间

int main() {
    EventBus events;
    auto auth = std::make_shared<TestAuth>();
    auto session = std::make_shared<auth_session::State>();
    MemorySync sync(auth, events, {{"max_confirmed_requests", 3}, {"max_confirmed_bytes", 2048}}, session);
    seed(sync);
    auto maintenance = sync.pending_maintenance();
    REGRESSION_CHECK(maintenance->try_acquire());
    bool write_rejected = false;
    try { sync.put_pending({"fenced", "epoch", {{"type", "user_text"}}, nullptr}); }
    catch (const std::runtime_error&) { write_rejected = true; }
    REGRESSION_CHECK(write_rejected);
    maintenance->release();
    PendingRequest image{
        "image",
        "epoch",
        {{"type", "user_image"},
         {"payload", {{"image_base64", std::string(4 * 1024 * 1024, 'A')}, {"image_client_path", "/first"}}}},
        nullptr};
    sync.put_pending(image).get();
    sync.confirm_pending("image", {{"ok", true}, {"index", 1}}).get();
    auto records = sync.list_pending().get();
    REGRESSION_CHECK(records.size() == 1 && records.front().body.is_null());
    image.body["payload"]["image_client_path"] = "/second";
    sync.put_pending(image).get();
    sync.confirm_pending("image", {{"ok", false}, {"index", 99}}).get();
    records = sync.list_pending().get();
    REGRESSION_CHECK(records.front().receipt.at("ok") == true && records.front().receipt.at("index") == 1);
    image.body["payload"]["image_base64"] = "different";
    expect_conflict(sync, image);
    image.epoch = "other";
    expect_conflict(sync, image);

    sync.put_pending({"unconfirmed", "epoch", {{"type", "user_text"}}, nullptr}).get();
    for (int i = 0; i < 100; ++i) {
        const auto id = "voice-" + std::to_string(i);
        PendingRequest voice{id,
                             "epoch",
                             {{"type", "user_voice"}, {"payload", {{"audio_base64", std::string(128 * 1024, 'B')}}}},
                             nullptr};
        sync.put_pending(voice).get();
        sync.confirm_pending(id, {{"ok", true}}).get();
        sync.put_pending(voice).get();
        records = sync.list_pending().get();
        REGRESSION_CHECK(records.size() <= 4);
        std::size_t retained{};
        for (const auto& record : records)
            retained += record.body.dump().size() + record.receipt.dump().size();
        REGRESSION_CHECK(retained < 2048);
    }
    records = sync.list_pending().get();
    std::size_t unconfirmed_count{};
    for (const auto& record : records) {
        if (record.receipt.is_null()) {
            ++unconfirmed_count;
            REGRESSION_CHECK(record.request_id == "unconfirmed");
        }
    }
    REGRESSION_CHECK(unconfirmed_count == 1);
    REGRESSION_CHECK(!maintenance->try_acquire());
    sync.put_pending({"large-receipt", "epoch", {{"type", "user_text"}}, nullptr}).get();
    sync.confirm_pending("large-receipt", {{"data", std::string(4096, 'x')}}).get();
    records = sync.list_pending().get();
    REGRESSION_CHECK(records.size() == 1 && records.front().request_id == "unconfirmed");
    expect_conflict(sync, {"image", "epoch", {{"type", "different"}}, nullptr});
    sync.put_pending({"imported",
                      "epoch",
                      {{"type", "user_image"}, {"payload", {{"image_base64", std::string(1024 * 1024, 'C')}}}},
                      {{"ok", true}}})
        .get();
    records = sync.list_pending().get();
    REGRESSION_CHECK(records.back().request_id == "imported" && records.back().body.is_null());
    expect_conflict(sync, {"imported", "epoch", {{"type", "different"}}, nullptr});
    sync.remove_pending("unconfirmed").get();
    records = sync.list_pending().get();
    for (const auto& record : records) {
        REGRESSION_CHECK(!record.receipt.is_null());
    }
    REGRESSION_CHECK(maintenance->try_acquire());
    constexpr unsigned writer_count = 6;
    constexpr unsigned attempts_per_writer = 16;
    std::atomic<unsigned> ready{};
    std::atomic<unsigned> rejected{};
    std::atomic<bool> start{};
    std::mutex ready_mutex;
    std::condition_variable ready_condition;
    std::vector<std::thread> writers;
    for (unsigned writer = 0; writer < writer_count; ++writer) {
        writers.emplace_back([&, writer] {
            ++ready;
            ready_condition.notify_one();
            while (!start.load(std::memory_order_acquire))
                std::this_thread::yield();
            for (unsigned attempt = 0; attempt < attempts_per_writer; ++attempt) {
                try {
                    sync.put_pending({"barrier-" + std::to_string(writer) + "-" + std::to_string(attempt),
                                      "epoch", {{"type", "user_text"}}, nullptr})
                        .get();
                } catch (const std::runtime_error&) {
                    ++rejected;
                }
            }
        });
    }
    bool all_ready = false;
    {
        std::unique_lock lock(ready_mutex);
        all_ready = ready_condition.wait_for(lock, std::chrono::seconds(5), [&] {
            return ready.load(std::memory_order_acquire) == writer_count;
        });
    }
    start.store(true, std::memory_order_release);
    for (auto& writer : writers)
        writer.join();
    REGRESSION_CHECK(all_ready);
    REGRESSION_CHECK(rejected.load() == writer_count * attempts_per_writer);
    maintenance->release();
    sync.put_pending({"barrier-released", "epoch", {{"type", "user_text"}}, nullptr}).get();
    std::cout << "memory confirmation regression: PASS\n";
}
