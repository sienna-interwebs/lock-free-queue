#include "queues/mpmc_queue/queue.hpp"
#include <iostream>
#include<thread>
#include<vector>

void producing(MpmcQueue& q, int start) {

    int successful = 0;
    while (successful < 1000000) {
        bool result = q.put(start);
        if (result) {
            successful++;
            start++;
        }
    }
}

void consuming(MpmcQueue& q, std::vector<int>& seen, int& garbage) {

    int value;
    int successful = 0;
    while (successful < 1000000) {
        bool result = q.take(value);
        if (result) {
            if (value < 1 || value > 2000000) {
                garbage++;
            }
            else {
                seen[value]++;
            }
            successful++;

        }
    }
}


int main() {

    std::vector<int> seen(2000001, 0);
    std::vector<int> seen1(2000001, 0);
    std::vector<int> seen2(2000001, 0);


    int value = 0;
    int counter = 0;

    int lost = 0;
    int remained = 0;
    int duplicated = 0;

    int garbage1 = 0;
    int garbage2 = 0;

    MpmcQueue q(4);

    std::thread producer1(producing, std::ref(q), 1);
    std::thread producer2(producing, std::ref(q), 1000001);
    std::thread consumer1(consuming, std::ref(q), std::ref(seen1), std::ref(garbage1));
    std::thread consumer2(consuming, std::ref(q), std::ref(seen2), std::ref(garbage2));

    producer1.join();
    producer2.join();
    consumer1.join();
    consumer2.join();

    for (int i{0}; i < 2000001; i++) {
        seen[i] = seen1[i] + seen2[i];
    }

    int garbage = garbage1 + garbage2;

    while (q.take(value)){

        counter++;
        if (value < 1 || value > 2000000) {
            garbage++;
        }
        else {
            seen[value]++;
        }

    }

    std::cout << counter << "\n";

    for (int i{1}; i < 2000001; i++) {

        if (seen[i] == 0) {
            lost++;
        }
        else {
            remained++;
        }
        if (seen[i] > 1) {
            duplicated++;
        }

    }

    std::cout << "items available: " << remained << "\n";
    std::cout << "items lost: " << lost << "\n";
    std::cout << "items duplicated: " << duplicated << "\n";
    std::cout << "items garbage: " << garbage << "\n";

}

