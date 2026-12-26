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

            if (this->collection[snapshot & this->mask].label.load(std::memory_order_acquire) < snapshot + 1)  {
                return false;
            }
            else if (this->collection[snapshot & this->mask].label.load(std::memory_order_acquire) > snapshot + 1) {

                snapshot = this->position.load(std::memory_order_relaxed); 
            }
            else if (this->collection[snapshot & this->mask].label.load(std::memory_order_acquire) == snapshot +1) {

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


            if (snapshot - this->position.load(std::memory_order_acquire) >= static_cast<size_t>(this->collection.size())) {
                if (this->position.load(std::memory_order_acquire) > this->put_index.load(std::memory_order_acquire)) {
                    std::abort();
                }

                return false;
            }

            
            if (this->collection[snapshot & this->mask].label.load(std::memory_order_acquire) == snapshot) {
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
