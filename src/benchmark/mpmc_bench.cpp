#include "queues/mpmc_queue/queue.hpp"
#include "stats/stats.hpp"
#include<iostream>
#include<vector>
#include<thread>
#include<chrono>
#include<future>

void producing(MpmcQueue& q, int start, int amount, std::shared_future<void> start_signal) {
    start_signal.wait();

    int successful = 0;
    while (successful < amount) {
        bool result = q.put(start + successful);
        if (result) {
            successful++;
        }
    }
}

void consuming(MpmcQueue& q, int amount, std::vector<int>& seen, std::shared_future<void> start_signal) {
    start_signal.wait();

    int value;
    int successful = 0;
    while (successful < amount) {
        bool result = q.take(value);
        if (result) {
            seen[value]++;
            successful++;
        }
    }
}

bool run_trial(int producers, int consumers, int p2exp, int items, Stats& collector) {
    MpmcQueue q(p2exp);

    int total = producers * items;

    std::promise<void> my_promise;
    auto go_future = my_promise.get_future().share();

    std::vector<std::thread> threads;
    std::vector<std::vector<int>> seen(consumers, std::vector<int>(total + 1, 0));

    for (int i{0}; i < producers; i++) {
        threads.emplace_back(producing, std::ref(q), i * items + 1, items, go_future);
    }

    for (int i{0}; i < consumers; i++) {
        threads.emplace_back(consuming, std::ref(q), total / consumers, std::ref(seen[i]), go_future);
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

    int value;
    while (q.take(value)) {
        merged[value]++;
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

    if (lost > 0 || duplicated > 0 || merged[0] > 0) {
        std::cout << "items lost: " << lost << " ; items duplicated: " << duplicated << " ; zeros: " << merged[0] << "\n";
        return false;
    }

    return true;
}

void run_config(int producers, int consumers, int p2exp, int items, int trials) {

    Stats collector;
    int bad = 0;

    for (int i{0}; i < trials; i++) {
        bool correct = run_trial(producers, consumers, p2exp, items, collector);
        if (correct == false) {
            bad++;
        }
    }

    std::cout << "producers: " << producers << " ; consumers: " << consumers << " ; capacity: " << (1 << p2exp) << "\n";

    collector.print(1 << p2exp);

    double total = producers * items;
    std::cout << "median throughput: " << total / collector.percentile(50.0) / 1000.0 << " Mops/s\n";
    std::cout << "bad trials: " << bad << "/" << trials << "\n\n";
}

int main() {

    run_config(2, 2, 10, 2000000, 7);

}
