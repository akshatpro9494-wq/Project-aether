#include <catch2/catch_test_macros.hpp>

#include "aether/jobs/scheduler.hpp"

#include <atomic>
#include <numeric>
#include <stdexcept>
#include <vector>

TEST_CASE("PULSE job completion, dependencies, and parallel_for", "[jobs]") {
    aether::jobs::Scheduler sched;
    REQUIRE(sched.initialize(3).has_value());

    SECTION("Dependency DAG ordering") {
        std::vector<int> order;
        std::mutex m;

        auto j1 = sched.submit([&]() {
            std::lock_guard<std::mutex> lk(m);
            order.push_back(1);
        });
        auto j2 = sched.submit([&]() {
            std::lock_guard<std::mutex> lk(m);
            order.push_back(2);
        }, nullptr, std::span(&j1, 1));
        auto j3 = sched.submit([&]() {
            std::lock_guard<std::mutex> lk(m);
            order.push_back(3);
        }, nullptr, std::span(&j2, 1));

        sched.wait(j3);
        REQUIRE(j3.is_complete());
        REQUIRE(order == std::vector<int>{1, 2, 3});
    }

    SECTION("Nested job execution from worker threads does not deadlock") {
        std::atomic<int> total{0};
        aether::jobs::JobGroup outer;
        for (int i = 0; i < 32; ++i) {
            sched.submit([&]() {
                aether::jobs::JobGroup inner;
                for (int k = 0; k < 16; ++k) {
                    sched.submit([&]() { total.fetch_add(1, std::memory_order_relaxed); }, &inner);
                }
                sched.wait(inner);
            }, &outer);
        }
        sched.wait(outer);
        REQUIRE(total.load() == 32 * 16);
    }

    SECTION("Parallel-for correctness across large array") {
        constexpr std::size_t N = 100000;
        std::vector<std::uint64_t> data(N, 0);
        sched.parallel_for(0, N, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                data[i] = i * 2 + 1;
            }
        });
        for (std::size_t i = 0; i < N; ++i) {
            REQUIRE(data[i] == i * 2 + 1);
        }
    }

    SECTION("Exception propagation across dependencies and JobGroup") {
        aether::jobs::JobGroup group;
        bool downstream_ran = false;

        auto failing = sched.submit([]() {
            throw std::runtime_error("intentional job failure");
        }, &group);

        auto dependent = sched.submit([&]() {
            downstream_ran = true;
        }, &group, std::span(&failing, 1));

        sched.wait(group);
        REQUIRE(failing.has_failed());
        REQUIRE(dependent.has_failed());
        REQUIRE(!downstream_ran);
        REQUIRE(group.has_failed());
        REQUIRE_THROWS_AS(group.rethrow_if_failed(), std::runtime_error);
    }

    sched.shutdown();
}
