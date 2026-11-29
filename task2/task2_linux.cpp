#include "task2_linux.h"
#include "generator_linux.h"
#include "sync_linux.h"
#include "metrics_linux.h"
#include <pthread.h>
#include <stdlib.h>
#include <vector>

namespace rl {

const char* mode_name(Mode m) {
    switch (m) {
        case Mode::SEQ: return "SEQ";
        case Mode::UNSAFE: return "UNSAFE";
        case Mode::SYNC: return "SYNC";
        case Mode::SYNC_ALT: return "SYNC_ALT";
        default: return "LOCAL_REDUCE";
    }
}

// 1 токен = 10^6 мікротокенів: поповнення = (мкс) * (токенів/с) без округлень, однаково в Win і Linux
static const int64_t kTok = 1000000;

struct alignas(64) Bucket {           // один клієнт = одна кеш-лінія
    pthread_mutex_t lock;             // використовується в SYNC_ALT і LOCAL_REDUCE
    int64_t tokens;                   // мікротокени
    int64_t last_ts;                  // мітка останнього поповнення, мкс
    uint64_t allowed_c;               // скільки запитів клієнта дозволено
};
struct Ctx {
    Mode mode; Params p; int K; int64_t cap; const Dataset* ds;
    std::vector<Bucket> buckets;
    pthread_mutex_t global_lock;      // використовується в SYNC і SYNC_ALT (статистика)
    uint64_t g_allowed = 0, g_rejected = 0;   // глобальна статистика
};
struct alignas(64) Worker {
    Ctx* c = nullptr; int tid = 0; StartGate* gate = nullptr;
    uint64_t allowed = 0, rejected = 0, viol = 0;   // локальні результати потоку
    double work_ms = 0;                             // тривалість циклу обробки цього потоку, мс
};

// Одна неподільна операція над клієнтом: поповнення за міткою + перевірка + списання.
// B = Bucket (звичайний доступ) або volatile Bucket (UNSAFE: без захисту, але без "згортання" компілятором)
template <class B>
static inline bool decide(B& b, int64_t ts, int64_t rate, int64_t cap, bool& bad) {
    int64_t last = b.last_ts;
    int64_t t = b.tokens;
    if (ts > last) { t += (ts - last) * rate; b.last_ts = ts; }
    if (t > cap) t = cap;
    bool ok = t >= kTok;
    if (ok) { t -= kTok; b.allowed_c = b.allowed_c + 1; }
    b.tokens = t;
    if (t < 0 || t > cap) bad = true;            // інваріант 0..capacity
    return ok;
}
static inline void lk(pthread_mutex_t* m) { if (pthread_mutex_lock(m) != 0) abort(); }
static inline void ul(pthread_mutex_t* m) { if (pthread_mutex_unlock(m) != 0) abort(); }

static void run_range(Worker& w) {
    Ctx& c = *w.c;
    const Params& p = c.p;
    const Dataset& ds = *c.ds;
    const uint64_t N = p.requests, step = (uint64_t)c.K;
    const int64_t cap = c.cap, rate = p.rate_per_sec;
    switch (c.mode) {
    case Mode::SEQ:
        for (uint64_t i = 0; i < N; ++i) {
            Request r = ds.at(i);
            bool bad = false;
            bool ok = decide(c.buckets[r.client], r.ts_us, rate, cap, bad);
            if (bad) ++w.viol;
            if (ok) ++w.allowed; else ++w.rejected;
        }
        break;
    case Mode::UNSAFE: {                          // без жодної синхронізації
        volatile uint64_t* ga = &c.g_allowed; volatile uint64_t* gr = &c.g_rejected;
        for (uint64_t i = w.tid; i < N; i += step) {
            Request r = ds.at(i);
            volatile Bucket& b = c.buckets[r.client];
            bool bad = false;
            bool ok = decide(b, r.ts_us, rate, cap, bad);
            if (bad) ++w.viol;
            if (ok) *ga = *ga + 1; else *gr = *gr + 1;
        }
        break; }
    case Mode::SYNC:                              // один глобальний mutex на все
        for (uint64_t i = w.tid; i < N; i += step) {
            Request r = ds.at(i);
            bool bad = false;
            lk(&c.global_lock);
            bool ok = decide(c.buckets[r.client], r.ts_us, rate, cap, bad);
            if (ok) ++c.g_allowed; else ++c.g_rejected;
            ul(&c.global_lock);
            if (bad) ++w.viol;
        }
        break;
    case Mode::SYNC_ALT:                          // mutex на клієнта + короткий глобальний mutex для статистики
        for (uint64_t i = w.tid; i < N; i += step) {
            Request r = ds.at(i);
            Bucket& b = c.buckets[r.client];
            bool bad = false;
            lk(&b.lock);
            bool ok = decide(b, r.ts_us, rate, cap, bad);
            ul(&b.lock);
            lk(&c.global_lock);
            if (ok) ++c.g_allowed; else ++c.g_rejected;
            ul(&c.global_lock);
            if (bad) ++w.viol;
        }
        break;
    case Mode::LOCAL_REDUCE:                      // mutex на клієнта + локальна статистика, об'єднання після join
        for (uint64_t i = w.tid; i < N; i += step) {
            Request r = ds.at(i);
            Bucket& b = c.buckets[r.client];
            bool bad = false;
            lk(&b.lock);
            bool ok = decide(b, r.ts_us, rate, cap, bad);
            ul(&b.lock);
            if (bad) ++w.viol;
            if (ok) ++w.allowed; else ++w.rejected;
        }
        break;
    }
}
static void* thread_main(void* arg) {
    Worker* w = static_cast<Worker*>(arg);
    w->gate->wait();
    double t = wall_now_ms();
    run_range(*w);
    w->work_ms = wall_now_ms() - t;
    return nullptr;
}

Result run_limiter(Mode mode, int K, const Params& p, const Dataset& ds) {
    Ctx c; c.mode = mode; c.p = p; c.K = (mode == Mode::SEQ) ? 1 : K; c.cap = p.capacity_tokens * kTok; c.ds = &ds;
    c.buckets.resize(kClients);
    for (auto& b : c.buckets) {
        check(pthread_mutex_init(&b.lock, nullptr), "pthread_mutex_init(bucket)");
        b.tokens = c.cap; b.last_ts = 0; b.allowed_c = 0;     // відро повне на старті
    }
    check(pthread_mutex_init(&c.global_lock, nullptr), "pthread_mutex_init(global)");
    std::vector<Worker> ws(c.K);
    for (int i = 0; i < c.K; ++i) { ws[i].c = &c; ws[i].tid = i; }

    double w0, w1, c0, c1;
    if (mode == Mode::SEQ) {
        w0 = wall_now_ms(); c0 = cpu_now_ms();
        run_range(ws[0]);
        ws[0].work_ms = wall_now_ms() - w0;
        w1 = wall_now_ms(); c1 = cpu_now_ms();
    } else {
        w0 = wall_now_ms(); c0 = cpu_now_ms();   // у вимірювану фазу входить і створення потоків
        StartGate gate(c.K + 1);
        std::vector<pthread_t> th(c.K);
        for (int i = 0; i < c.K; ++i) {
            ws[i].gate = &gate;
            check(pthread_create(&th[i], nullptr, thread_main, &ws[i]), "pthread_create");
        }
        gate.wait();
        for (int i = 0; i < c.K; ++i) check(pthread_join(th[i], nullptr), "pthread_join");
        w1 = wall_now_ms(); c1 = cpu_now_ms();
    }

    Result r{};
    r.mode = mode; r.K = c.K; r.wall_ms = w1 - w0; r.cpu_ms = c1 - c0;
    r.mem_kb = peak_mem_kb();
    if (mode == Mode::SEQ || mode == Mode::LOCAL_REDUCE) {
        for (auto& w : ws) { r.allowed += w.allowed; r.rejected += w.rejected; }
    } else { r.allowed = c.g_allowed; r.rejected = c.g_rejected; }
    for (auto& w : ws) r.inst_range_viol += w.viol;
    for (auto& w : ws) if (w.work_ms > r.work_ms) r.work_ms = w.work_ms;

    uint64_t sum_c = 0;
    for (auto& b : c.buckets) {                   // перевірка інваріантів після завершення
        if (b.tokens < 0 || b.tokens > c.cap) ++r.final_range_viol;
        sum_c += b.allowed_c;
        if ((int64_t)b.allowed_c * kTok > c.cap + p.rate_per_sec * b.last_ts) ++r.conservation_viol;
    }
    r.total_ok = (r.allowed + r.rejected == p.requests);
    r.sum_ok = (sum_c == r.allowed);
    r.inv_ok = r.total_ok && r.sum_ok && !r.inst_range_viol && !r.final_range_viol && !r.conservation_viol;

    for (auto& b : c.buckets) pthread_mutex_destroy(&b.lock);
    pthread_mutex_destroy(&c.global_lock);
    return r;
}
}