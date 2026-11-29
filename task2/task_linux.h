#pragma once
enum class Mode { UNSAFE, LOCK, ATOMIC, LOCAL_REDUCE };
const char* mode_name(Mode m);

struct Result {
    Mode mode; int K; long long M;
    long long expected, actual, lost;
    double wall_ms, cpu_ms;
};
Result run_counter(Mode mode, int K, long long M);
