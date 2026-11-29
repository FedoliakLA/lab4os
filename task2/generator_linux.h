#pragma once
#include <stdint.h>
#include <vector>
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

// Набір даних у пам'яті: 2 байти на запит (клієнт і джитер мітки). Генерується ДО вимірювання,
// тому час генерації не входить у час жодного режиму.
struct Dataset {
    std::vector<uint8_t> client, jitter;
    uint64_t n = 0;
    inline Request at(uint64_t i) const {
        Request r; r.client = client[i]; r.ts_us = (int64_t)i * kStepUs + jitter[i]; return r;
    }
};
void build_dataset(Dataset& d, uint64_t seed, uint64_t n);
// Контрольна сума набору: FNV-1a-подібне згортання 64-бітних слів (client, ts)
uint64_t dataset_checksum(const Dataset& d);