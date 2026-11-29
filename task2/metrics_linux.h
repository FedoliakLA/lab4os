#pragma once
double wall_now_ms();  // clock_gettime(CLOCK_MONOTONIC)
double cpu_now_ms();   // getrusage(RUSAGE_SELF): user+sys
long peak_mem_kb();  // getrusage: ru_maxrss, піковий RSS процесу, КБ