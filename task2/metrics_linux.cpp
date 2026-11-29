#include "metrics_linux.h"
#include <time.h>
#include <sys/resource.h>
#include <stdio.h>
#include <stdlib.h>

double wall_now_ms() {
    timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) { perror("clock_gettime"); exit(1); }
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}
double cpu_now_ms() {
    rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) != 0) { perror("getrusage"); exit(1); }
    return (ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) * 1000.0 +
           (ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1000.0;
}
long peak_mem_kb() {
    rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) != 0) { perror("getrusage"); exit(1); }
    return ru.ru_maxrss;   // у Linux ru_maxrss вимірюється в кілобайтах
}