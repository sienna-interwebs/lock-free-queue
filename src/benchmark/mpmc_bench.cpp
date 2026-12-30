#include "queues/mpmc_queue/queue.hpp"
#include "stats/stats.hpp"
#include<iostream>
#include<vector>
#include<thread>
#include<chrono>
#include<future>
#include<string>
#include<pthread.h>
#include<sched.h>

int pick_core(std::string pinning, int index) {

    if (pinning == "p") {
        return 4 + index % 4;
    }
    else if (pinning == "e") {
        return index % 4;
    }

    return -1;
}

void pin_thread(int core) {

    if (core < 0) {
        return;
    }

    cpu_set_t cores;
    CPU_ZERO(&cores);
    CPU_SET(core, &cores);

    int result = pthread_setaffinity_np(pthread_self(), sizeof(cores), &cores);

    if (result != 0) {
        std::cout << "pinning to core " << core << " failed with error " << result << "\n";
    }
    else if (sched_getcpu() != core) {
        std::cout << "asked for core " << core << " but landed on core " << sched_getcpu() << "\n";
    }
}

void producing(MpmcQueue& q, int start, int amount, int core, bool yielding, std::shared_future<void> start_signal) {
    pin_thread(core);
    start_signal.wait();

    int successful = 0;
    while (successful < amount) {
        bool result = q.put(start + successful);
        if (result) {
            successful++;
        }
        else if (yielding) {
            std::this_thread::yield();
        }
    }
}

void consuming(MpmcQueue& q, int amount, int total, int core, bool yielding, std::vector<int>& seen, int& garbage, std::shared_future<void> start_signal) {
    pin_thread(core);
    start_signal.wait();

    int value;
    int successful = 0;
    while (successful < amount) {
        bool result = q.take(value);
        if (result) {
            if (value < 1 || value > total) {
                garbage++;
            }
            else {
                seen[value]++;
            }
            successful++;
        }
        else if (yielding) {
            std::this_thread::yield();
        }
    }
}

bool run_trial(int producers, int consumers, int p2exp, int items, std::string pinning, bool yielding, Stats& collector) {
    MpmcQueue q(p2exp);

    int total = producers * items;

    std::promise<void> my_promise;
    auto go_future = my_promise.get_future().share();

    std::vector<std::thread> threads;
    std::vector<std::vector<int>> seen(consumers, std::vector<int>(total + 1, 0));
    std::vector<int> garbage(consumers, 0);

    for (int i{0}; i < producers; i++) {
        threads.emplace_back(producing, std::ref(q), i * items + 1, items, pick_core(pinning, i), yielding, go_future);
    }

    for (int i{0}; i < consumers; i++) {
        threads.emplace_back(consuming, std::ref(q), total / consumers, total, pick_core(pinning, producers + i), yielding, std::ref(seen[i]), std::ref(garbage[i]), go_future);
    }

    auto ti = std::chrono::steady_clock::now();

    my_promise.set_value();

    for (auto& t : threads) {
        t.join();
    }

    auto tf = std::chrono::steady_clock::now();

    std::chrono::duration<double, std::milli> delta_t = tf - ti;

    collector.add_trial(delta_t.count());

    std::vector<int> merged(total + 1, 0);

    for (auto& consumer_seen : seen) {
        for (int i{0}; i < total + 1; i++) {
            merged[i] += consumer_seen[i];
        }
    }

    int total_garbage = 0;

    for (int g : garbage) {
        total_garbage += g;
    }

    int value;
    while (q.take(value)) {
        if (value < 1 || value > total) {
            total_garbage++;
        }
        else {
            merged[value]++;
        }
    }

    int lost = 0;
    int duplicated = 0;

    for (int i{1}; i < total + 1; i++) {

        if (merged[i] == 0) {
            lost++;
        }
        if (merged[i] > 1) {
            duplicated++;
        }

    }

    if (lost > 0 || duplicated > 0 || total_garbage > 0) {
        std::cout << "items lost: " << lost << " ; items duplicated: " << duplicated << " ; garbage: " << total_garbage << "\n";
        return false;
    }

    return true;
}

void run_config(int producers, int consumers, int p2exp, int items, std::string pinning, bool yielding, int trials) {

    Stats collector;
    int bad = 0;

    for (int i{0}; i < trials; i++) {
        bool correct = run_trial(producers, consumers, p2exp, items, pinning, yielding, collector);
        if (correct == false) {
            bad++;
        }
    }

    std::cout << "producers: " << producers << " ; consumers: " << consumers << " ; capacity: " << (1 << p2exp) << " ; pinning: " << pinning << " ; retry: " << (yielding ? "yield" : "spin") << "\n";

    collector.print(1 << p2exp);

    double total = producers * items;
    std::cout << "median throughput: " << total / collector.percentile(50.0) / 1000.0 << " Mops/s\n";
    std::cout << "bad trials: " << bad << "/" << trials << "\n\n";
}

int main(int argc, char** argv) {

    if (argc > 1 && std::string(argv[1]) == "oversubscribed") {
        run_config(4, 1, 2, 2000, "p", false, 3);
        run_config(1, 4, 2, 2000, "p", false, 3);
        run_config(4, 4, 4, 2000, "p", false, 3);
        return 0;
    }

    if (argc > 1 && std::string(argv[1]) == "1x1p") {
        run_config(1, 1, 10, 4000000, "p", false, 7);
        return 0;
    }

    if (argc > 1 && std::string(argv[1]) == "1x1e") {
        run_config(1, 1, 10, 4000000, "e", false, 7);
        return 0;
    }

    run_config(1, 1, 10, 4000000, "p", false, 7);
    run_config(1, 1, 10, 4000000, "e", false, 7);
    run_config(1, 1, 10, 4000000, "none", false, 7);
    run_config(2, 2, 10, 2000000, "p", false, 7);
    run_config(2, 2, 10, 2000000, "none", false, 7);
    run_config(1, 3, 10, 3000000, "none", false, 7);
    run_config(3, 1, 10, 1000000, "none", false, 7);
    run_config(4, 4, 10, 1000000, "none", false, 7);

    run_config(2, 2, 2, 2000000, "p", false, 7);
    run_config(2, 2, 16, 2000000, "p", false, 7);

    run_config(4, 1, 2, 200000, "p", true, 3);
    run_config(1, 4, 2, 200000, "p", true, 3);
    run_config(4, 4, 4, 200000, "p", true, 3);

}
