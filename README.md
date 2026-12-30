# lock-free ring buffer 

## overview 

bounded ring buffers in c++, built one concurrency guarantee at a time: spsc, then mpsc, then mpmc. each version has to answer two questions -- does it ever lose or duplicate a value, and how fast is it -- and every claim below comes with the experiment behind it.


## what the queue really is 

in essence, we are dealing with a data structure that is first in, first out (FIFO). the catch is that there are bounds -- a finite number of things we can hold. a visual to help: 

``` text 
ring-buffer of size 4: 

[slot 0] -> [slot 1] -> [slot 2] -> [slot 3] -> [slot 0] -> [slot 1] -> [slot 2] -> [slot 3] -> [slot 0] ... 

```

this is where the name "ring-buffer" is derived from; it's essentially a circular object, hence it's a "ring" of sorts. 

## functionality (most versatile version so far)

### mpmc ring buffer 

essentially, a vector of `Slot`s. the vector is given its size `n` at construction time, where the size of the vector (what will serve as the base of our ring buffer) is 2<sup>n</sup>. 

each `Slot` object holds a value and is given an atomic label. the label is the basis for mpmc functionality. 

we have two atomic indices `put_index` and `position` (both `std::atomic<size_t>`) that track the write and read positions (respectively). 

an integer `mask` is also declared for bitmasking. since the size is a power of 2, `index & mask` gives the same answer as `index % size`. an AND is about as cheap as an instruction gets, while integer division takes several times longer (exactly how much depends on the chip).

the constructor sets both indices to 0 with relaxed ordering (no other thread can see the queue yet, so there's nothing to race with) and sets `mask` to `(1LL << n) - 1`.

after that, every slot gets its starting label, which is just its own index. slot 0 gets label 0, slot 1 gets label 1, and so on. this is the "this slot is empty and ready for a producer" state for the first lap around the ring.

### the labels (aka the whole trick)

the label on each slot tells everyone what state that slot is in, relative to whatever index they're holding. for a ring of size `size` and a ticket `i` (the value of `put_index` or `position` that a thread grabbed):

``` text
label == i            -> slot is empty, a producer holding ticket i can write here
label == i + 1        -> slot is full, a consumer holding ticket i can read here
label == i + size     -> slot was consumed, it's now empty for the producer on the next lap
```

so the label just keeps climbing forever, and each lap around the ring pushes it up by `size`. nobody ever needs a separate "full" or "empty" flag -- the number itself says whose turn it is.

a small walkthrough with a ring of size 4:

``` text
start:             labels = [0, 1, 2, 3]     put_index = 0, position = 0

put(a):            labels = [1, 1, 2, 3]     put_index = 1   (slot 0 went 0 -> 1, full)
put(b):            labels = [1, 2, 2, 3]     put_index = 2   (slot 1 went 1 -> 2, full)
take() -> a:       labels = [4, 2, 2, 3]     position  = 1   (slot 0 went 1 -> 0 + 4, free for lap 2)
```

when a producer eventually comes back around with ticket 4, it lands on slot `4 & 3 = 0`, sees label 4, and knows it's allowed to write.

### the one size that breaks it

the whole label scheme falls apart with a ring of size 1 (`MpmcQueue q(0)`). with one slot, "full for ticket `i`" is `i + 1`, and "empty for ticket `i + 1`" is also `i + 1`. same number, two meanings. so the queue can never tell that it's full:

``` text
put 1 -> true
put 2 -> true     (should be false, the queue is full)
put 3 -> true
take  -> spins forever
```

`put()` just keeps overwriting the one slot, and the label ends up so far ahead that `take()` lands in the `label > snapshot + 1` case every single time and never gets out. this happens with just one thread, no race needed. any size of 2 or more is fine, so the queue needs at least 2 slots. right now nothing stops you from asking for 1.

### put()

1. grab a snapshot of `put_index`.
2. look at the label of the slot at `snapshot & mask` (acquire load).
3. compare:
    - `label == snapshot`: the slot is ours to claim. try a CAS on `put_index` from `snapshot` to `snapshot + 1`. if it works, write the value, then bump the label by 1 (`label += 1`) so consumers know it's full.
    - `label < snapshot`: the slot still has a value from the last lap that nobody took yet. the queue is full, so return `false`.
    - `label > snapshot`: another producer already beat us to this slot. our snapshot is stale, so reload `put_index` and try again.

the important bit here is the order: claim the ticket first, write the value second, publish (bump the label) last. if the label went up before the value was written, a consumer could read garbage. this was exactly the bug the mpsc version ran into (see experiments below).

### take()

it's basically the mirror image of `put()`:

1. grab a snapshot of `position`.
2. look at the label of the slot at `snapshot & mask` (acquire load).
3. compare:
    - `label == snapshot + 1`: there's a value waiting for us. try a CAS on `position` from `snapshot` to `snapshot + 1`. if it works, read the value, then set the label to `snapshot + size` (release store) so the producer on the next lap can reuse it.
    - `label < snapshot + 1`: nothing has been written here yet. the queue is empty, so return `false`.
    - `label > snapshot + 1`: another consumer already took this one. reload `position` and try again.

if the CAS fails, `compare_exchange_strong` writes the current value of `position` back into `snapshot` for us, so the loop just goes around again with a fresh ticket.

### memory ordering

the indices (`put_index` and `position`) only use relaxed ordering, which sounds scary but is fine here. they're only used to hand out tickets -- they never protect the value itself.

the label is what actually does the synchronizing. the producer writes the value and *then* bumps the label, and the consumer loads the label (with acquire semantics) *before* reading the value. that pairing guarantees that if the consumer sees the new label, it also sees the value that was written before it. same thing in the other direction: the consumer hands the slot back with a release store, and the next producer's acquire load sees it.

one detail: the producer's `label += 1` isn't a release store. it's a read-modify-write with the default ordering, `seq_cst`. `seq_cst` includes everything release does, so it's correct, it's just stronger (and possibly slower) than it needs to be. a plain `store(snapshot + 1, std::memory_order_release)` would be enough, since only the producer that won the CAS ever touches that label at that point.

switching the index operations over to relaxed shaved about 2 ns off the single-threaded round trip.

### not strictly lock-free

there are no locks in the code, but the queue doesn't fully meet the definition of lock-free either. lock-free means that if any one thread gets paused, the rest can still make progress. here, a producer that wins its CAS on `put_index` and then gets paused (say the scheduler takes its core) before it bumps the label leaves that slot claimed but not published. consumers reach that slot, see `label < snapshot + 1`, and `take()` returns `false` as if the queue were empty, even if later slots are full. once the ring wraps around, producers get stuck behind that slot too. a consumer paused between its CAS and its label store blocks things the same way.

nothing gets lost or corrupted, and everything picks back up as soon as the paused thread runs again. but while it's paused, everyone else waits on it, which is exactly the problem locks have. this is a known tradeoff for this style of bounded queue.

### cacheline alignment

every `Slot`, plus `position` and `put_index`, is marked `alignas(128)`. a cacheline is the chunk of memory the CPU moves around between cores. apple silicon is commonly said to use 128-byte lines (most x86 chips use 64), but i couldn't confirm that from this machine: `getconf LEVEL1_DCACHE_LINESIZE` says 64, and sysfs leaves the line size blank. the measurements below are the best evidence i have.

without the alignment, `put_index` and `position` could end up on the same cacheline. then every time a producer bumps `put_index`, the consumer's copy of `position` gets invalidated too, even though it didn't change. this is called false sharing, and it's a sneaky way to lose a ton of speed.

the tradeoff is memory: each slot is only a `size_t` and an `int` (16 bytes), but it now takes up a full 128 bytes. for a ring of 2<sup>10</sup> that's 128 KiB instead of 16 KiB.

i measured three versions by swapping the alignment on `Slot` in `queue.hpp` by hand (in a copy of the repo, so this isn't something you can rerun with a flag) and running the 1x1 and 2x2 unpinned configs from `mpmc_bench` (capacity 1024, clang, 3 runs each, so each cell is the lowest and highest median):

| slot alignment | 1 producer / 1 consumer | 2 producers / 2 consumers |
| --- | --- | --- |
| none (16-byte slots, packed) | 23.7 - 24.4 Mops/s | 13.2 - 13.8 Mops/s |
| `alignas(64)` | 19.8 - 27.4 Mops/s | 15.0 - 15.2 Mops/s |
| `alignas(128)` | 20.0 - 24.2 Mops/s | 15.4 - 15.6 Mops/s |

with one producer and one consumer, the unpinned runs wander too much to call a winner. the ranges all overlap. once there's real contention (2x2), padding the slots out helps by roughly 10-15% over packed slots. 64 and 128 come out close, with 128 a little ahead in every run. that's consistent with 128-byte lines, but it's not a big enough gap to prove it.

an earlier g++ run of this same comparison showed packed slots clearly winning at 1x1 and 64 losing at 2x2. that doesn't show up with clang, so treat the old result as a compiler difference, not a property of the queue.

## how we got here

the mpmc queue didn't show up out of nowhere. each version was built because the one before it broke in a specific, measurable way:

1. **mutex spsc** -- the simplest possible version, a lock around everything. a baseline.
2. **atomic spsc** -- one producer, one consumer, no locks. just two atomic indices. this is fast, but only safe with exactly one producer and one consumer.
3. **mpsc** -- multiple producers, one consumer. producers claim slots with a CAS, and each slot gets a ready flag so claiming a slot and publishing a value are two separate steps.
4. **mpmc** -- multiple producers *and* multiple consumers. the bool ready flag turns into the atomic label, since a bool can't tell you which lap you're on.

## experiments

these live in `src/experiments/` and each one exists to prove (or break) something:

- **`spsc_race`**: two producers and one consumer on the spsc queue, then counts how many values were lost or duplicated. values go missing, since both producers can grab the same slot. thread sanitizer also flags a producer/producer race in `put()`. that's the proof that spsc really does mean *single* producer.
- **`mpsc_race`**: the same test on the mpsc queue. with CAS claiming, 0 lost, 0 duplicated. adding a concurrent consumer also exposed reads of slots that had been claimed but not written yet, which is what led to the ready flag.
- **`mpsc_wrap`**: same idea, but with a tiny queue so the indices wrap around a bunch of times and slots get reused constantly.
- **`mpmc_race`**: 2 producers and 2 consumers sharing a queue of size 2<sup>4</sup> = 16. each producer pushes 1,000,000 unique values, then we count how many times each value was seen.

thread sanitizer doesn't run on asahi linux, so the tsan results above are from macos. asahi uses 16K pages, which gives a 47-bit virtual address space, and clang's tsan only knows how to handle 39, 42 or 48 bits. so any tsan build just dies at startup:

``` text
FATAL: ThreadSanitizer: unsupported VMA range
FATAL: Found 47 - Supported 39, 42 and 48
```

that means **the mpmc queue has never been run under tsan**. everything below about mpmc correctness comes from counting values, not from a race detector.

latest `mpmc_race` result (clang, 10 runs in a row, all 10 identical):

``` text
items available: 2000000
items lost: 0
items duplicated: 0
items garbage: 0
```

each consumer keeps its own `seen` vector (merged after the threads join), so two consumers can never bump the same counter at the same time and hide a duplicate. older versions of `mpmc_race` had both consumers share one `seen` vector, so their clean results could have been hiding duplicates. only results from the per-consumer version count. anything that isn't a value somebody put gets counted as garbage instead of used as an index. making one consumer do `value = -5;` after every take gives 1,000,000 garbage, 1,000,000 lost, 0 duplicated, and no crash.

## benchmarks

benchmarks use google benchmark and live in `src/benchmark/queue_bench.cpp`. each one does a round trip: `put()` a value, then `take()` it back.

| benchmark | threads | time per round trip | throughput |
| --- | --- | --- | --- |
| spsc round trip (checked) | 1 | 13.8 ns | ~73M items/s |
| spsc round trip (unchecked) | 1 | 13.8 ns | -- |
| mpsc round trip (checked) | 1 | 15.6 ns | ~64M items/s |
| mpsc round trip (unchecked) | 1 | 15.6 ns | ~64M items/s |
| mpmc round trip (single thread) | 1 | 10.1 ns | ~99M items/s |
| mpmc round trip (checked) | 4 | 368 ns | ~10.9M items/s |
| mpmc round trip (unchecked) | 4 | 381 ns | ~10.5M items/s |

(medians of 10 repetitions, except mpmc unchecked, which is one run. clang 21, release build, on an M1 running asahi linux with CPU frequency scaling on, so take them with a grain of salt.)

single-threaded, mpmc is actually *faster* than spsc (10.1 vs 13.8 ns), which it has no obvious reason to be, since it does strictly more work per operation. that was true with g++ too, and it's still unexplained. until i figure it out, i don't trust any single-threaded comparison between the queues. the big jump only shows up once four threads are fighting over the same queue. every thread is hammering the same two indices with CAS, so the cachelines holding `put_index` and `position` bounce between cores constantly, and failed CASes mean retries. that's the cost of letting anyone put and anyone take.

one thing worth knowing: a plain `std::mutex` ring also did a single-threaded round trip in ~10 ns (an older g++ measurement, not rerun, and `mutex_spsc` isn't built by cmake). with nobody else around, a lock is basically free. so the single-threaded number doesn't say much about lock-free vs locks. all of the difference shows up under contention.

### throughput (`mpmc_bench`)

`src/benchmark/mpmc_bench.cpp` is the "what happens when real threads share the queue" benchmark. producers and consumers all start together on a `std::promise` signal (same trick as `benchmark.cpp`), each producer puts its own range of values, and the clock stops once every thread is done. `Stats` collects the time per trial.

every trial also checks itself, using the same `seen[value]++` idea as `mpmc_race`. each consumer gets its own `seen` vector, so two consumers never write to the same counter at the same time (if they shared one and both took the same value at once, the two `++`s could collide and hide the duplicate). after all the threads are done, the vectors get merged, anything still sitting in the queue gets drained into the merged tally too, and then we count:

- **lost:** values that never came out
- **duplicated:** values that came out more than once
- **garbage:** anything that isn't a value somebody actually put (0, negative, or bigger than the biggest value). these get counted instead of used as an index, since `seen[-5]++` would write outside the vector and could crash or quietly mess up memory

so a run can't look fast while it's secretly broken. to make sure the check actually catches things, i ran it against a broken copy of the queue where `put()` bumps the label *before* writing the value. every trial failed, with tens of thousands of lost values and almost exactly as many duplicates (a consumer grabs the stale value from the last lap, so the old value shows up twice and the new one never shows up at all). i also tested the garbage guard by making one consumer do `value = -5;` after every take. no crash, garbage came out exactly equal to that consumer's share of the values, lost matched it, and duplicated stayed at 0. on the real queue, every trial below came back clean.

it can also pin threads to specific cores. on the M1, cores 0-3 are the efficiency cores (icestorm, 2064 MHz max) and 4-7 are the performance cores (firestorm, 2988 MHz max). you can see that in `/sys/devices/system/cpu/cpu*/cpufreq/cpuinfo_max_freq`. pinning uses `pthread_setaffinity_np`, and each thread checks with `sched_getcpu()` that it actually landed where it asked to. this part only works on linux. macos has no `pthread_setaffinity_np`, so there's no direct way to do the same thing there.

median of 7 trials, clang, `alignas(128)`, threads spin until `put()`/`take()` works. i ran the whole sweep three times, so each cell is the lowest and highest median across those three runs:

| producers | consumers | capacity | pinning | throughput |
| --- | --- | --- | --- | --- |
| 1 | 1 | 1024 | performance cores | 20.6 - 22.8 Mops/s |
| 1 | 1 | 1024 | efficiency cores | 35.1 - 37.3 Mops/s |
| 1 | 1 | 1024 | none | 19.3 - 24.9 Mops/s |
| 2 | 2 | 1024 | performance cores | 15.5 - 17.4 Mops/s |
| 2 | 2 | 1024 | none | 15.3 - 16.6 Mops/s |
| 1 | 3 | 1024 | none | 13.5 - 14.3 Mops/s |
| 3 | 1 | 1024 | none | 16.5 - 16.7 Mops/s |
| 4 | 4 | 1024 | none | 4.8 - 4.9 Mops/s |
| 2 | 2 | 4 | performance cores | 15.8 - 17.2 Mops/s |
| 2 | 2 | 65536 | performance cores | 16.2 - 17.5 Mops/s |

what stands out:

- **more threads is slower, not faster.** it peaks at one producer and one consumer, and by 4x4 (8 threads, so the efficiency cores get dragged in too) it's down to ~5 Mops/s. for comparison, a plain `std::mutex` ring (an older g++ measurement on the side, not rerun) got about 4-7 Mops/s in most of these setups, and as low as 2 in the worst one. so lock-free is 2.5-6x faster at low thread counts, and that gap mostly closes at 4x4.
- **capacity barely matters** past a handful of slots. 4 vs 65536 came out 15.8 - 17.2 vs 16.2 - 17.5, and those ranges overlap, so there's no real difference i can point to.
- **pin your threads if you want numbers you can compare.** the pinned runs barely move between sweeps. the unpinned ones can wander by up to ~30% (unpinned 1x1 went anywhere from 19.3 to 24.9), because the scheduler puts threads on different cores every time.
- **1x1 is faster on the efficiency cores**, which i did not expect, and it's happened in every run so far. see below.

### why are the efficiency cores faster? (still open)

`perf stat -e cycles,instructions` on `mpmc_bench 1x1p` and `mpmc_bench 1x1e` (the whole process, so setup and checking are counted too):

| run | instructions | cycles | IPC |
| --- | --- | --- | --- |
| 1x1 on performance cores | ~4.0 billion | ~7.2 billion | ~0.55 |
| 1x1 on efficiency cores | ~3.7 billion | ~3.3 billion | ~1.1 |

both do about the same amount of work, but the performance cores spend way more cycles on it. so they're stalling, not doing extra work. my best guess is that they're waiting on cache lines moving between the producer's core and the consumer's core, but that's a guess. i can't measure it yet: the asahi PMU drivers only expose two named events, `cycles` and `instructions`. the driver does accept raw 8-bit event numbers (`apple_firestorm_pmu/event=0x../`), but apple doesn't document what they mean, so i haven't relied on any of them.

### spinning vs yielding

the scariest result is what happens when there are more spinning threads than cores. if you pin 4 producers and 1 consumer onto the 4 performance cores with a tiny queue, the throughput falls off a cliff:

| producers | consumers | capacity | retry | throughput |
| --- | --- | --- | --- | --- |
| 4 | 1 | 4 | spin | ~0.002 Mops/s |
| 4 | 1 | 4 | yield | 6.3 - 6.9 Mops/s |
| 1 | 4 | 4 | spin | ~0.002 Mops/s |
| 1 | 4 | 4 | yield | 5.7 - 6.7 Mops/s |
| 4 | 4 | 16 | spin | 0.004 - 0.251 Mops/s |
| 4 | 4 | 16 | yield | 6.7 - 9.1 Mops/s |

(clang, 3 runs each. the yield rows come from the main sweep, the spin rows from `mpmc_bench oversubscribed`.)

that's anywhere from ~30x to ~3000x slower, and the 4x4 spin case is all over the place from run to run. nothing is lost or duplicated, it's still correct, it's just crawling. the reason is that a spinning thread never gives up its core. if the one thread that could make progress (say the consumer, when the queue is full) is stuck waiting for a core, the producers burn their whole time slice retrying `put()` on a full queue. calling `std::this_thread::yield()` after a failed attempt hands the core back and fixes it.

the spin trials also take suspiciously round amounts of time (4x1 lands on ~3992 to ~3999 ms, 1x4 on ~992 ms, run after run), which looks like the stuck thread only gets a turn when the scheduler steps in on some fixed interval. i haven't dug into that yet.

the queue itself never yields, it just returns `false`. so whoever calls it decides how to wait, and if there might ever be more threads than cores, that caller needs to back off.

## building and running

everything you need is in `shell.nix`: cmake, google benchmark, gdb and perf. the shell uses `clangStdenv`, so `cc`/`c++` are clang and cmake picks clang up without any extra flags. (plain `mkShell` uses gcc's stdenv, which is how the older g++ numbers happened even though clang was installed.)

``` sh
nix-shell
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build

./build/mpmc_race                    # correctness check
./build/queue_bench                  # round trip benchmarks
./build/mpmc_bench                   # throughput sweep, a few minutes
./build/mpmc_bench oversubscribed    # the spin-only runs, ~20 s
./build/mpmc_bench 1x1p              # just 1x1 on the performance cores (for perf)
./build/mpmc_bench 1x1e              # just 1x1 on the efficiency cores (for perf)

perf stat -e cycles,instructions ./build/mpmc_bench 1x1p
```

cmake remembers which compiler it found the first time, so after switching compilers (for example, moving from the old gcc shell to this one), wipe the build folder first:

``` sh
rm -rf build
```

not everything in `src/` is built by cmake yet:

- `src/queues/mutex_spsc/` (the mutex baseline)
- `src/tests/queue_test.cpp`
- `src/benchmark/benchmark.cpp` and `benchmark.hpp`
