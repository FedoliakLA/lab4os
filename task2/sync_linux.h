#pragma once
#include <pthread.h>
void check(int rc, const char* what);   // завершує програму при rc != 0

// Бар'єр старту: усі потоки стартують цикл одночасно
class StartGate {
    pthread_barrier_t b;
public:
    explicit StartGate(unsigned n);
    ~StartGate();
    void wait();
    StartGate(const StartGate&) = delete;
    StartGate& operator=(const StartGate&) = delete;
};
