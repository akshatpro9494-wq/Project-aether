#include "aether/core/version.hpp"
#include "aether/ecs/components.hpp"
#include "aether/ecs/registry.hpp"
#include "aether/jobs/scheduler.hpp"
#include "aether/platform/platform.hpp"

#include <atomic>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

double process_cpu_seconds() {
#if defined(_WIN32)
    return 0.0;
#else
    struct timespec ts{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) == 0) {
        return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
    }
    return 0.0;
#endif
}

struct JobBenchResult {
    std::uint32_t workers{0};
    double independent_100k_ms{0.0};
    double throughput_jobs_per_sec{0.0};
    double parallel_for_1m_ms{0.0};
    double nested_16k_ms{0.0};
    double idle_cpu_percent_200ms{0.0};
};

JobBenchResult bench_jobs(std::uint32_t workers) {
    JobBenchResult res;
    res.workers = workers;
    aether::jobs::Scheduler sched;
    (void)sched.initialize(workers);

    // 1. Independent job throughput (100k small jobs)
    {
        constexpr int kJobs = 100000;
        std::atomic<int> counter{0};
        aether::jobs::JobGroup grp;
        const auto t0 = Clock::now();
        for (int i = 0; i < kJobs; ++i) {
            sched.submit([&counter]() { counter.fetch_add(1, std::memory_order_relaxed); }, &grp);
        }
        sched.wait(grp);
        const auto t1 = Clock::now();
        res.independent_100k_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        res.throughput_jobs_per_sec = static_cast<double>(kJobs) / (res.independent_100k_ms / 1000.0);
    }

    // 2. Parallel-for workload (1M elements)
    {
        constexpr std::size_t N = 1000000;
        std::vector<float> arr(N, 1.0f);
        const auto t0 = Clock::now();
        sched.parallel_for(0, N, [&](std::size_t b, std::size_t e) {
            for (std::size_t i = b; i < e; ++i) {
                arr[i] = arr[i] * 1.001f + 0.5f;
            }
        });
        const auto t1 = Clock::now();
        res.parallel_for_1m_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    }

    // 3. Nested jobs (256 outer x 64 inner = 16,384 jobs)
    {
        std::atomic<int> count{0};
        aether::jobs::JobGroup outer;
        const auto t0 = Clock::now();
        for (int o = 0; o < 256; ++o) {
            sched.submit([&]() {
                aether::jobs::JobGroup inner;
                for (int i = 0; i < 64; ++i) {
                    sched.submit([&]() { count.fetch_add(1, std::memory_order_relaxed); }, &inner);
                }
                sched.wait(inner);
            }, &outer);
        }
        sched.wait(outer);
        const auto t1 = Clock::now();
        res.nested_16k_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    }

    // 4. Idle CPU utilization over 200ms sleep
    {
        const double cpu0 = process_cpu_seconds();
        const auto w0 = Clock::now();
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        const double cpu1 = process_cpu_seconds();
        const double wall = std::chrono::duration<double>(Clock::now() - w0).count();
        res.idle_cpu_percent_200ms = wall > 0.0 ? ((cpu1 - cpu0) / wall) * 100.0 : 0.0;
    }

    sched.shutdown();
    return res;
}

struct EcsBenchResult {
    std::size_t entity_count{0};
    double create_ms{0.0};
    double iterate_ms{0.0};
    double destroy_ms{0.0};
};

EcsBenchResult bench_ecs(std::size_t count) {
    EcsBenchResult res;
    res.entity_count = count;

    aether::ecs::Registry reg;
    reg.reserve_entities(count);
    std::vector<aether::ecs::EntityId> ids;
    ids.reserve(count);

    const auto c0 = Clock::now();
    for (std::size_t i = 0; i < count; ++i) {
        auto e = reg.create_entity();
        reg.emplace<aether::ecs::TransformComponent>(e, aether::ecs::TransformComponent{
            .transform = {.position = {static_cast<float>(i), 1.0f, -2.0f}},
        });
        reg.emplace<aether::ecs::RenderableComponent>(e);
        ids.push_back(e);
    }
    const auto c1 = Clock::now();
    res.create_ms = std::chrono::duration<double, std::milli>(c1 - c0).count();

    volatile float sink = 0.0f;
    const auto i0 = Clock::now();
    reg.view<aether::ecs::TransformComponent, aether::ecs::RenderableComponent>(
        [&](aether::ecs::EntityId, aether::ecs::TransformComponent& tf, aether::ecs::RenderableComponent& rnd) {
            tf.transform.position.y += 0.01f * rnd.tint.x;
            sink = tf.transform.position.y;
        });
    const auto i1 = Clock::now();
    (void)sink;
    res.iterate_ms = std::chrono::duration<double, std::milli>(i1 - i0).count();

    const auto d0 = Clock::now();
    for (auto e : ids) {
        reg.destroy_entity(e);
    }
    const auto d1 = Clock::now();
    res.destroy_ms = std::chrono::duration<double, std::milli>(d1 - d0).count();

    return res;
}

} // namespace

int main(int argc, char** argv) {
    std::filesystem::path out_path = "benchmark_results/cpu_benchmarks.json";
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string_view(argv[i]) == "--out") {
            out_path = argv[i + 1];
        }
    }

    const auto sys = aether::platform::query_system_info();
    std::vector<JobBenchResult> job_results;
    for (std::uint32_t w : {1U, 2U, std::max(1U, sys.logical_cpu_count > 1 ? sys.logical_cpu_count - 1 : 1U)}) {
        job_results.push_back(bench_jobs(w));
    }

    std::vector<EcsBenchResult> ecs_results;
    for (std::size_t n : {std::size_t(1000), std::size_t(10000), std::size_t(100000), std::size_t(1000000)}) {
        ecs_results.push_back(bench_ecs(n));
    }

    std::ostringstream json;
    json << std::fixed << std::setprecision(4);
    json << "{\n"
         << "  \"engine_version\": \"" << aether::core::kEngineVersionString << "\",\n"
         << "  \"hardware\": {\n"
         << "    \"os\": \"" << sys.os_name << "\",\n"
         << "    \"cpu\": \"" << sys.cpu_name << "\",\n"
         << "    \"logical_threads\": " << sys.logical_cpu_count << ",\n"
         << "    \"total_ram_mib\": " << sys.total_ram_mib << "\n"
         << "  },\n"
         << "  \"pulse_benchmarks\": [\n";
    for (std::size_t i = 0; i < job_results.size(); ++i) {
        const auto& r = job_results[i];
        json << "    {\"workers\": " << r.workers
             << ", \"independent_100k_ms\": " << r.independent_100k_ms
             << ", \"jobs_per_sec\": " << r.throughput_jobs_per_sec
             << ", \"parallel_for_1m_ms\": " << r.parallel_for_1m_ms
             << ", \"nested_16k_ms\": " << r.nested_16k_ms
             << ", \"idle_cpu_percent\": " << r.idle_cpu_percent_200ms << "}"
             << (i + 1 < job_results.size() ? "," : "") << "\n";
    }
    json << "  ],\n  \"ecs_benchmarks\": [\n";
    for (std::size_t i = 0; i < ecs_results.size(); ++i) {
        const auto& r = ecs_results[i];
        json << "    {\"entities\": " << r.entity_count
             << ", \"create_ms\": " << r.create_ms
             << ", \"iterate_ms\": " << r.iterate_ms
             << ", \"destroy_ms\": " << r.destroy_ms << "}"
             << (i + 1 < ecs_results.size() ? "," : "") << "\n";
    }
    json << "  ]\n}\n";

    std::error_code ec;
    if (out_path.has_parent_path()) {
        std::filesystem::create_directories(out_path.parent_path(), ec);
    }
    std::ofstream out(out_path, std::ios::out | std::ios::trunc);
    out << json.str();
    out.close();

    std::cout << json.str();
    return 0;
}
