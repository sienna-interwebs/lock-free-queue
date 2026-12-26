#ifndef MPMC_QUEUE_HPP
#define MPMC_QUEUE_HPP

#include<iostream>
#include<vector>
#include<atomic>

class MpmcQueue {
    private:

        struct Slot {
            std::atomic<bool> ready{false};
            int value;
        };

        std::vector<Slot> collection;
        alignas(128) std::atomic<size_t> position;
        alignas(128) std::atomic<size_t> put_index;
        int mask;

    public:

        MpmcQueue(int p2exp);

        bool take(int& value);

        bool put(int value);

};

#endif
