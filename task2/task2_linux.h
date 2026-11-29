#pragma once
#include <stdint.h>
#include "generator_linux.h"
namespace rl {
enum class Mode { SEQ, UNSAFE, SYNC, SYNC_ALT, LOCAL_REDUCE };
const char* mode_name(Mode m);

struct Params {
    uint64_t seed, requests;
    int64_t capacity_tokens;   // ємність відра, токенів
    int64_t rate_per_sec;      // поповнення, токенів/с на клієнта (0 = без поповнення)
};
struct Result {
    Mode mode; int K;
    uint64_t allowed, rejected;        // глобальна статистика
    uint64_t inst_range_viol;          // миттєві виходи токенів за 0..capacity (у потоках)
    uint64_t final_range_viol;         // клієнти з токенами поза 0..capacity після завершення
    uint64_t conservation_viol;        // клієнти, що видали більше токенів, ніж було (ємність + поповнення)
    bool total_ok;                     // allowed + rejected == requests
    bool sum_ok;                       // сума лічильників клієнтів == глобальний allowed
    bool inv_ok;                       // усі інваріанти виконано
    double wall_ms, cpu_ms;
    double work_ms;                    // найдовший час циклу обробки серед потоків (Twork), мс
    long mem_kb;                       // піковий розмір пам'яті процесу, КБ
};
Result run_limiter(Mode mode, int K, const Params& p, const Dataset& ds);
}