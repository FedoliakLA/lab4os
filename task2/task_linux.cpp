#include "task_linux.h"
#include "sync_linux.h"
#include "metrics_linux.h"
#include <atomic>
#include <vector>
#include <pthread.h>

const char* mode_name(Mode m) {
    switch (m) {
        case Mode::UNSAFE: return "UNSAFE";
        case Mode::LOCK: return "LOCK";
        case Mode::ATOMIC: return "ATOMIC";
        default: return "LOCAL_REDUCE";
    }
}

struct Shared {
    Mode mode; long long M;
    volatile long long unsafe_counter = 0;   // volatile: щоб компілятор не згорнув цикл у одне додавання
    long long locked_counter = 0;            // під захистом mutex
    std::atomic<long long> atomic_counter{0};
    pthread_mutex_t mutex;
};
struct alignas(64) Worker {                  // alignas: без false sharing
    Shared* sh; StartGate* gate; long long local = 0;
};

static void* worker(void* p) {
    Worker* w = static_cast<Worker*>(p);
    Shared* s = w->sh;
    const long long M = s->M;
    w->gate->wait();
    switch (s->mode) {
    case Mode::UNSAFE:                       // read-modify-write без захисту
        for (long long i = 0; i < M; ++i) s->unsafe_counter = s->unsafe_counter + 1;
        break;
    case Mode::LOCK:
        for (long long i = 0; i < M; ++i) {
            check(pthread_mutex_lock(&s->mutex), "pthread_mutex_lock");
            ++s->locked_counter;
            check(pthread_mutex_unlock(&s->mutex), "pthread_mutex_unlock");
        }
        break;
    case Mode::ATOMIC:
        for (long long i = 0; i < M; ++i) s->atomic_counter.fetch_add(1);
        break;
    case Mode::LOCAL_REDUCE: {
        volatile long long local = 0;        // приватний лічильник потоку
        for (long long i = 0; i < M; ++i) local = local + 1;
        w->local = local;                    // одне записування наприкінці
        break;
    }
    }
    return nullptr;
}

Result run_counter(Mode mode, int K, long long M) {
    Shared sh; sh.mode = mode; sh.M = M;
    check(pthread_mutex_init(&sh.mutex, nullptr), "pthread_mutex_init");
    StartGate gate(K + 1);
    std::vector<Worker> ws(K);
    std::vector<pthread_t> th(K);
    for (int i = 0; i < K; ++i) {
        ws[i].sh = &sh; ws[i].gate = &gate;
        check(pthread_create(&th[i], nullptr, worker, &ws[i]), "pthread_create");
    }
    double w0 = wall_now_ms(), c0 = cpu_now_ms();
    gate.wait();                             // старт усіх потоків
    for (int i = 0; i < K; ++i) check(pthread_join(th[i], nullptr), "pthread_join");
    double w1 = wall_now_ms(), c1 = cpu_now_ms();

    long long actual = 0;
    switch (mode) {
        case Mode::UNSAFE: actual = sh.unsafe_counter; break;
        case Mode::LOCK: actual = sh.locked_counter; break;
        case Mode::ATOMIC: actual = sh.atomic_counter.load(); break;
        case Mode::LOCAL_REDUCE: for (auto& w : ws) actual += w.local; break;  // об'єднання після join
    }
    check(pthread_mutex_destroy(&sh.mutex), "pthread_mutex_destroy");
    Result r{mode, K, M, (long long)K * M, actual, (long long)K * M - actual, w1 - w0, c1 - c0};
    return r;
}
