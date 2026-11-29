#pragma once
#include <stdint.h>
// Детермінований генератор запитів (однаковий алгоритм у Windows і Linux).
// splitmix64; запит i залежить тільки від (seed, i), тож масив не потрібен.
struct Request { uint32_t client; int64_t ts_us; };
const int kClients = 100;
const int64_t kStepUs = 100;   // крок між запитами, мкс (+ джитер 0..99 мкс, мітки строго зростають)

inline uint64_t splitmix64(uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}
inline Request request_at(uint64_t seed, uint64_t i) {
    uint64_t h = splitmix64(seed ^ (i * 0xD1B54A32D192ED03ULL));
    Request r;
    r.client = (uint32_t)((h >> 33) % kClients);
    r.ts_us = (int64_t)i * kStepUs + (int64_t)((h & 0xFFFFFFFFULL) % (uint64_t)kStepUs);
    return r;
}
// Контрольна сума набору: FNV-1a-подібне згортання 64-бітних слів (client, ts) перших n запитів
uint64_t dataset_checksum(uint64_t seed, uint64_t n);
