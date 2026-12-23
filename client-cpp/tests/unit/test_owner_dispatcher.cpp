#include <agentluo/kernel/module_manager.hpp>
#include <gtest/gtest.h>
#include <atomic>
#include <condition_variable>
#include <chrono>
#include <mutex>
#include <stdexcept>
#include <future>
#include <thread>

namespace {
using namespace agentluo;
TEST(OwnerDispatcher, CrossThreadBoundIdentityAndOwnerExecution) {
    EventBus events;
    ServiceRegistry services;
    ModuleManager manager(events, services);
    std::shared_ptr<OwnerDispatcher> dispatcher;
    auto library = std::make_shared<int>(1);
    {
        ResourceScope scope({"bound", library});
        ModuleContext context(events, services, agentluo::ModuleConfig{}, manager.owner_dispatcher(), RuntimePaths{});
        dispatcher = context.owner_dispatcher();
    }
    const auto owner = std::this_thread::get_id();
    bool called = false;
    std::thread worker([&] {
        ResourceScope other({"other", {}});
        EXPECT_EQ(dispatcher->post([&] {
            EXPECT_EQ(std::this_thread::get_id(), owner);
            EXPECT_EQ(current_resource_identity().owner, "bound");
            EXPECT_EQ(current_resource_identity().library, library);
            called = true;
        }), OwnerDispatchCode::Accepted);
    });
    worker.join();
    EXPECT_FALSE(called);
    manager.tick_all(0);
    EXPECT_TRUE(called);
}
TEST(OwnerDispatcher, EmptyFullAndRetainedClosedHandle) {
    EventBus events;
    ServiceRegistry services;
    std::shared_ptr<OwnerDispatcher> retained;
    {
        ModuleManager manager(events, services);
        retained = manager.owner_dispatcher();
        EXPECT_EQ(retained->post({}), OwnerDispatchCode::EmptyTask);
        for (std::size_t index = 0; index < OwnerDispatcher::kQueueCapacity; ++index)
            ASSERT_EQ(retained->post([] {}), OwnerDispatchCode::Accepted);
        EXPECT_EQ(retained->post([] {}), OwnerDispatchCode::QueueFull);
        manager.tick_all(0);
        EXPECT_EQ(retained->post([] {}), OwnerDispatchCode::Accepted);
    }
    EXPECT_EQ(retained->post([] {}), OwnerDispatchCode::Closed);
}
struct ReenterOnDestroy {
    std::shared_ptr<OwnerDispatcher> dispatcher;
    std::atomic<unsigned>& destroyed;
    ~ReenterOnDestroy() {
        const auto code = dispatcher->post([] {});
        EXPECT_TRUE(code == OwnerDispatchCode::Accepted || code == OwnerDispatchCode::Closed);
        ++destroyed;
    }
};
TEST(OwnerDispatcher, CancellationAndConcurrentCloseDestroyCapturesOutsideLock) {
    EventBus events;
    ServiceRegistry services;
    auto manager = std::make_unique<ModuleManager>(events, services);
    auto dispatcher = manager->owner_dispatcher();
    std::atomic<unsigned> destroyed{};
    auto capture = std::shared_ptr<ReenterOnDestroy>(new ReenterOnDestroy{dispatcher, destroyed});
    ASSERT_EQ(dispatcher->post([capture] {}), OwnerDispatchCode::Accepted);
    capture.reset();
    manager->unload_all();
    EXPECT_EQ(destroyed.load(), 1u);
    std::atomic<bool> entered{};
    std::thread caller([&] {
        entered = true;
        while (dispatcher->post([] {}) != OwnerDispatchCode::Closed) {}
    });
    while (!entered.load())
        std::this_thread::yield();
    capture = std::shared_ptr<ReenterOnDestroy>(new ReenterOnDestroy{dispatcher, destroyed});
    // The queue may already be full; rejected captures must also be released outside the lock.
    (void)dispatcher->post([capture] {});
    capture.reset();
    manager.reset();
    caller.join();
    EXPECT_EQ(destroyed.load(), 2u);
    EXPECT_EQ(dispatcher->post([] {}), OwnerDispatchCode::Closed);
}
TEST(OwnerDispatcher, UnloadAllCancelsDetachedBatch) {
    EventBus events;
    ServiceRegistry services;
    ModuleManager manager(events, services);
    auto dispatcher = manager.owner_dispatcher();
    bool ran = false;
    ASSERT_EQ(dispatcher->post([&] { manager.unload_all(); }), OwnerDispatchCode::Accepted);
    ASSERT_EQ(dispatcher->post([&] { ran = true; }), OwnerDispatchCode::Accepted);
    manager.tick_all(0);
    EXPECT_FALSE(ran);
}
TEST(OwnerDispatcher, TaskExceptionsDoNotAbortDetachedBatch) {
    EventBus events;
    ServiceRegistry services;
    ModuleManager manager(events, services);
    auto dispatcher = manager.owner_dispatcher();
    std::vector<int> trace;
    ASSERT_EQ(dispatcher->post([&] {
        trace.push_back(1);
        throw std::runtime_error("task failure");
    }), OwnerDispatchCode::Accepted);
    ASSERT_EQ(dispatcher->post([&] {
        trace.push_back(2);
        throw 42;
    }), OwnerDispatchCode::Accepted);
    ASSERT_EQ(dispatcher->post([&] { trace.push_back(3); }), OwnerDispatchCode::Accepted);
    EXPECT_NO_THROW(manager.tick_all(0));
    EXPECT_EQ(trace, (std::vector<int>{1, 2, 3}));
}
TEST(OwnerDispatcher, ConcurrentProducersPreserveTasksAcrossInjectedExceptions) {
    EventBus events;
    ServiceRegistry services;
    ModuleManager manager(events, services);
    auto dispatcher = manager.owner_dispatcher();
    constexpr unsigned rounds = 12;
    constexpr unsigned producer_count = 4;
    constexpr unsigned tasks_per_producer = 8;
    std::atomic<unsigned> ready{};
    std::atomic<bool> start{};
    std::atomic<unsigned> accepted{};
    std::atomic<unsigned> executed{};
    std::atomic<unsigned> injected_exceptions{};
    std::mutex ready_mutex;
    std::condition_variable ready_condition;
    std::vector<std::thread> producers;
    for (unsigned round = 0; round < rounds; ++round) {
        producers.clear();
        ready = 0;
        start = false;
        for (unsigned producer = 0; producer < producer_count; ++producer) {
            producers.emplace_back([&, round, producer] {
                ++ready;
                ready_condition.notify_one();
                while (!start.load(std::memory_order_acquire))
                    std::this_thread::yield();
                for (unsigned task = 0; task < tasks_per_producer; ++task) {
                    const bool inject = (round + producer + task) % 5 == 0;
                    const auto code = dispatcher->post([&, inject] {
                        ++executed;
                        if (inject) {
                            ++injected_exceptions;
                            throw std::runtime_error("injected owner task failure");
                        }
                    });
                    if (code == OwnerDispatchCode::Accepted)
                        ++accepted;
                }
            });
        }
        {
            std::unique_lock lock(ready_mutex);
            if (!ready_condition.wait_for(lock, std::chrono::seconds(5), [&] {
                    return ready.load(std::memory_order_acquire) == producer_count;
                })) {
                start.store(true, std::memory_order_release);
                lock.unlock();
                for (auto& producer_thread : producers)
                    producer_thread.join();
                FAIL() << "producer start barrier timed out";
                return;
            }
        }
        start.store(true, std::memory_order_release);
        for (auto& producer : producers)
            producer.join();
        EXPECT_EQ(accepted.load(), (round + 1) * producer_count * tasks_per_producer);
        EXPECT_NO_THROW(manager.tick_all(0));
        EXPECT_EQ(executed.load(), accepted.load());
    }
    EXPECT_GT(injected_exceptions.load(), 0u);
}
TEST(OwnerDispatcher, FailedTickIsSkippedUntilModuleReload) {
    EventBus events;
    ServiceRegistry services;
    ModuleManager manager(events, services);
    unsigned created = 0;
    unsigned failing_ticks = 0;
    unsigned nonstandard_ticks = 0;
    unsigned healthy_ticks = 0;
    struct TickProbe final : IModule {
        bool should_throw;
        unsigned& failing_ticks;
        TickProbe(bool fail, unsigned& count) : should_throw(fail), failing_ticks(count) {}
        ModuleManifest manifest() const override {
            ModuleManifest value{"tick-probe"};
            value.needs_main_thread_tick = true;
            return value;
        }
        void init(ModuleContext&) override {}
        void start() override {}
        void stop() override {}
        void shutdown() override {}
        void tick(double) override {
            ++failing_ticks;
            if (should_throw)
                throw std::runtime_error("tick failure");
        }
    };
    struct NonstandardProbe final : IModule {
        unsigned& ticks;
        explicit NonstandardProbe(unsigned& count) : ticks(count) {}
        ModuleManifest manifest() const override {
            ModuleManifest value{"nonstandard-probe"};
            value.needs_main_thread_tick = true;
            return value;
        }
        void init(ModuleContext&) override {}
        void start() override {}
        void stop() override {}
        void shutdown() override {}
        void tick(double) override {
            ++ticks;
            throw 42;
        }
    };
    struct HealthyProbe final : IModule {
        unsigned& ticks;
        explicit HealthyProbe(unsigned& count) : ticks(count) {}
        ModuleManifest manifest() const override {
            ModuleManifest value{"healthy-probe"};
            value.needs_main_thread_tick = true;
            return value;
        }
        void init(ModuleContext&) override {}
        void start() override {}
        void stop() override {}
        void shutdown() override {}
        void tick(double) override { ++ticks; }
    };
    manager.register_factory("tick-probe", [&] { return new TickProbe(created++ == 0, failing_ticks); });
    manager.register_factory("nonstandard-probe", [&] { return new NonstandardProbe(nonstandard_ticks); });
    manager.register_factory("healthy-probe", [&] { return new HealthyProbe(healthy_ticks); });
    ASSERT_TRUE(manager.load_module({"tick-probe"}));
    ASSERT_TRUE(manager.load_module({"nonstandard-probe"}));
    ASSERT_TRUE(manager.load_module({"healthy-probe"}));
    EXPECT_NO_THROW(manager.tick_all(0));
    EXPECT_EQ(failing_ticks, 1u);
    EXPECT_EQ(nonstandard_ticks, 1u);
    EXPECT_EQ(healthy_ticks, 1u);
    EXPECT_NO_THROW(manager.tick_all(0));
    EXPECT_EQ(failing_ticks, 1u);
    EXPECT_EQ(nonstandard_ticks, 1u);
    EXPECT_EQ(healthy_ticks, 2u);
    ASSERT_TRUE(manager.reload_module("tick-probe"));
    EXPECT_NO_THROW(manager.tick_all(0));
    EXPECT_EQ(failing_ticks, 2u);
    EXPECT_EQ(nonstandard_ticks, 1u);
    EXPECT_EQ(healthy_ticks, 3u);
}
TEST(OwnerDispatcher, WakeOutsideQueueLockAndCancelOnlyRetiredInstance) {
    EventBus events;
    ServiceRegistry services;
    ModuleManager manager(events, services);
    std::shared_ptr<OwnerDispatcher> bound;
    struct Probe final : IModule {
        std::shared_ptr<OwnerDispatcher>& slot;
        explicit Probe(std::shared_ptr<OwnerDispatcher>& output) : slot(output) {}
        ModuleManifest manifest() const override { return {"probe"}; }
        void init(ModuleContext& context) override { slot = context.owner_dispatcher(); }
        void start() override {}
        void stop() override {}
        void shutdown() override {}
    };
    manager.register_factory("probe", [&] { return new Probe(bound); });
    ASSERT_TRUE(manager.load_module({"probe"}));
    const auto old = bound;
    unsigned wakes = 0;
    manager.set_owner_wake_callback([&] {
        EXPECT_TRUE(manager.has_tick_modules());
        ++wakes;
    });
    std::vector<int> trace;
    manager.post([&] { EXPECT_TRUE(manager.reload_module("probe")); });
    ASSERT_EQ(old->post([&] { trace.push_back(1); }), OwnerDispatchCode::Accepted);
    manager.post([&] { trace.push_back(2); });
    manager.tick_all(0);
    EXPECT_EQ(old->post([] {}), OwnerDispatchCode::Closed);
    ASSERT_EQ(bound->post([&] { trace.push_back(3); }), OwnerDispatchCode::Accepted);
    manager.tick_all(0);
    EXPECT_EQ(trace, (std::vector<int>{2, 3}));
    EXPECT_EQ(wakes, 4u);
}
}
