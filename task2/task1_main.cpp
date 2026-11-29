// Лаба 4, завдання 1: стан перегонів (Linux, POSIX Threads)
// Запуск: ./task1 [--m 1000000] [--out results_task1_linux.csv]
#include "task_linux.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

// число з десятковою комою (для Excel з українською локаллю)
static std::string dec(double v) {
    char b[64];
    snprintf(b, sizeof b, "%.3f", v);
    for (char* c = b; *c; ++c) if (*c == '.') *c = ',';
    return b;
}

int task1_main(int argc, char** argv) {
    long long M = 1000000;
    const char* out = "results_task1_linux.csv";
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--m") && i + 1 < argc) M = atoll(argv[++i]);
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
    }
    if (M < 1000000) { fprintf(stderr, "M must be >= 1000000\n"); return 1; }
    FILE* f = fopen(out, "w");
    if (!f) { perror("fopen"); return 1; }
    fprintf(f, "mode;K;M;run;expected;actual;lost;wall_ms;cpu_ms\n");
    printf("%-13s %2s %9s %4s %12s %12s %12s %10s %10s\n",
           "mode", "K", "M", "run", "expected", "actual", "lost", "wall_ms", "cpu_ms");

    const int Ks[] = {1, 2, 4, 8};
    const Mode modes[] = {Mode::UNSAFE, Mode::LOCK, Mode::ATOMIC, Mode::LOCAL_REDUCE};
    for (int K : Ks) for (Mode m : modes) {
        int runs = (m == Mode::UNSAFE && K >= 4) ? 10 : 1;
        for (int r = 1; r <= runs; ++r) {
            Result x = run_counter(m, K, M);
            printf("%-13s %2d %9lld %4d %12lld %12lld %12lld %10.2f %10.2f\n", mode_name(m), K, M, r,
                   x.expected, x.actual, x.lost, x.wall_ms, x.cpu_ms);
            fprintf(f, "%s;%d;%lld;%d;%lld;%lld;%lld;%s;%s\n", mode_name(m), K, M, r,
                    x.expected, x.actual, x.lost, dec(x.wall_ms).c_str(), dec(x.cpu_ms).c_str());
        }
    }
    if (fclose(f) != 0) { perror("fclose"); return 1; }
    return 0;
}
