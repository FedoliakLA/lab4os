#include "generator_linux.h"
uint64_t dataset_checksum(uint64_t seed, uint64_t n) {
    uint64_t h = 1469598103934665603ULL;
    for (uint64_t i = 0; i < n; ++i) {
        Request r = request_at(seed, i);
        h = (h ^ (uint64_t)r.client) * 1099511628211ULL;
        h = (h ^ (uint64_t)r.ts_us) * 1099511628211ULL;
    }
    return h;
}
