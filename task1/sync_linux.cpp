#include "sync_linux.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void check(int rc, const char* what) {
    if (rc != 0) { fprintf(stderr, "%s failed: %s\n", what, strerror(rc)); exit(1); }
}
StartGate::StartGate(unsigned n) { check(pthread_barrier_init(&b, nullptr, n), "pthread_barrier_init"); }
StartGate::~StartGate() { pthread_barrier_destroy(&b); }
void StartGate::wait() {
    int rc = pthread_barrier_wait(&b);
    if (rc != 0 && rc != PTHREAD_BARRIER_SERIAL_THREAD) check(rc, "pthread_barrier_wait");
}
