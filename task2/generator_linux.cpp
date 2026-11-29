#include "generator_linux.h"

void build_dataset(Dataset& d, uint64_t seed, uint64_t n) {
    d.n = n;
    d.client.resize(n);
    d.jitter.resize(n);
    for (uint64_t i = 0; i < n; ++i) {
        Request r = request_at(seed, i);
        d.client[i] = (uint8_t)r.client;
        d.jitter[i] = (uint8_t)(r.ts_us - (int64_t)i * kStepUs);
    }
}
uint64_t dataset_checksum(const Dataset& d) {
    uint64_t h = 1469598103934665603ULL;
    for (uint64_t i = 0; i < d.n; ++i) {
        Request r = d.at(i);
        h = (h ^ (uint64_t)r.client) * 1099511628211ULL;
        h = (h ^ (uint64_t)r.ts_us) * 1099511628211ULL;
    }
    return h;
}