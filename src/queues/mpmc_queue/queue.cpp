#include "queues/mpmc_queue/queue.hpp"
#include<iostream>
#include<vector>
#include<atomic>


MpmcQueue::MpmcQueue(int p2exp) : collection(1LL << p2exp) {

        this->position.store(0, std::memory_order_relaxed);
        this->put_index.store(0, std::memory_order_relaxed);
        this->mask = (1LL << p2exp) - 1;
        int count{}; 
        while (count < (1LL << p2exp)) {

            this->collection[count].label.store(count, std::memory_order_relaxed);
            count++; 

        }

}

bool MpmcQueue::take(int& value) {

        size_t snapshot = this->position.load(std::memory_order_relaxed);

        while(true) {

            size_t load = this->collection[snapshot & this->mask].label.load(std::memory_order_acquire);

            if (load < snapshot + 1)  {
                return false;
            }
            else if (load > snapshot + 1) {

                snapshot = this->position.load(std::memory_order_relaxed); 
            }
            else if (load == snapshot +1) {

                if (this->position.compare_exchange_strong(snapshot, snapshot+1, std::memory_order_relaxed, std::memory_order_relaxed)) {
                    value = this->collection[snapshot & this->mask].value;
                    this->collection[snapshot & this->mask].label.store(snapshot+this->collection.size(), std::memory_order_release);
                    break;
                }
            }


        }


        return true;
}

bool MpmcQueue::put(int value) {

        size_t snapshot = this->put_index.load(std::memory_order_relaxed);

        while (true) {

            size_t load = this->collection[snapshot & this->mask].label.load(std::memory_order_acquire);
            
            if (load > snapshot) {
                snapshot = this->put_index.load(std::memory_order_relaxed); 
            }
            else if (load < snapshot) {

                
            std::fprintf(stderr, "full? snap=%zu label=%zu put=%zu pos=%zu\n", snapshot, load, put_index.load(), position.load());

                return false;
            }
            
            else if (load == snapshot) {
                if (this->put_index.compare_exchange_strong(snapshot, snapshot+1, std::memory_order_relaxed, std::memory_order_relaxed)) {
                    this->collection[snapshot & this->mask].value = value;
                    this->collection[snapshot & this->mask].label += 1 ;
                    break;
                }
            }

            snapshot = this->put_index.load(std::memory_order_relaxed); 
        }

        return true;
}
