#pragma once
double wall_now_ms();  // clock_gettime(CLOCK_MONOTONIC)
double cpu_now_ms();   // getrusage(RUSAGE_SELF): user+sys
