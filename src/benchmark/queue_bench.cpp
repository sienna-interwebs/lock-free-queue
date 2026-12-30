#include <benchmark/benchmark.h>
#include "queues/mpsc_queue/queue.hpp"
#include "queues/atomic_spsc/queue.hpp"
#include "queues/mpmc_queue/queue.hpp"

static void spsc_round_trip_checked_benchmark(benchmark::State& state) {
    Queue q(10);

    int value = 13;


    for (auto _ : state) {


        bool result_insertion = q.put(value);
        bool result_deletion = q.take(value);

        if (result_insertion) {


            benchmark::DoNotOptimize(result_insertion);

        }

        else {
            state.SkipWithError("put failed, queue full");
            break;
        }
        if (result_deletion) {
            benchmark::DoNotOptimize(result_deletion);
        }
        else {
            state.SkipWithError("take failed, queue empty");
            break;
        }
    }
    state.SetItemsProcessed(state.iterations());
}

static void spsc_round_trip_unchecked_benchmark(benchmark::State& state) {

    Queue q(10);

    int value = 13;

    for (auto _ : state) {


        bool result_insertion = q.put(value);
        bool result_deletion = q.take(value);

        benchmark::DoNotOptimize(result_insertion);
        benchmark::DoNotOptimize(result_deletion);

    }

}

static void mpsc_round_trip_checked_benchmark(benchmark::State& state) {
    MpscQueue q(10);

    int value = 13;


    for (auto _ : state) {


        bool result_insertion = q.put(value);
        bool result_deletion = q.take(value);

        if (result_insertion) {


            benchmark::DoNotOptimize(result_insertion);

        }

        else {
            state.SkipWithError("put failed, queue full");
            break;
        }
        if (result_deletion) {
            benchmark::DoNotOptimize(result_deletion);
        }
        else {
            state.SkipWithError("take failed, queue empty");
            break;
        }
    }
    state.SetItemsProcessed(state.iterations());
}

static void mpsc_round_trip_unchecked_benchmark(benchmark::State& state) {

    MpscQueue q(10);

    int value = 13;

    for (auto _ : state) {


        bool result_insertion = q.put(value);
        bool result_deletion = q.take(value);

        benchmark::DoNotOptimize(result_insertion);
        benchmark::DoNotOptimize(result_deletion);

    }

    state.SetItemsProcessed(state.iterations());

}

static void mpmc_single_thread_round_trip_benchmark(benchmark::State& state) {

    MpmcQueue r(10);

    int value = 13;

    for (auto _ : state) {


        bool result_insertion = r.put(value);
        bool result_deletion = r.take(value);

        if (result_insertion == false || result_deletion == false) {
            state.SkipWithError("round trip failed");
            break;
        }

        benchmark::DoNotOptimize(result_insertion);
        benchmark::DoNotOptimize(result_deletion);

    }

    state.SetItemsProcessed(state.iterations());
}

MpmcQueue p(10);

static void mpmc_round_trip_checked_benchmark(benchmark::State& state) {
    

    int value = 13;


    for (auto _ : state) {


        bool result_insertion = p.put(value);

        bool result_deletion = false; 

         if (result_insertion) {


            benchmark::DoNotOptimize(result_insertion);

        }

        else {
            state.SkipWithError("put failed, queue full");
            break;
        }

        while (result_deletion == false) {

            result_deletion = p.take(value);

        }


        if (result_deletion) {
            benchmark::DoNotOptimize(result_deletion);
        }
        else {
            state.SkipWithError("take failed, queue empty");
            break;
        }
    }

     state.SetItemsProcessed(state.iterations());
}

MpmcQueue q(10);

static void mpmc_round_trip_unchecked_benchmark(benchmark::State& state) {

    int value = 13;

    for (auto _ : state) {


        bool result_insertion = q.put(value);
        bool result_deletion = q.take(value);

        benchmark::DoNotOptimize(result_insertion);
        benchmark::DoNotOptimize(result_deletion);

    }

     state.SetItemsProcessed(state.iterations());

}






BENCHMARK(spsc_round_trip_checked_benchmark)->Repetitions(10);
BENCHMARK(spsc_round_trip_unchecked_benchmark)->Repetitions(10);
BENCHMARK(mpsc_round_trip_unchecked_benchmark)->Repetitions(10);
BENCHMARK(mpsc_round_trip_checked_benchmark)->Repetitions(10);
BENCHMARK(mpmc_single_thread_round_trip_benchmark)->Repetitions(10);
BENCHMARK(mpmc_round_trip_unchecked_benchmark)->Threads(4);
BENCHMARK(mpmc_round_trip_checked_benchmark)->Threads(4)->Repetitions(10);

BENCHMARK_MAIN();
