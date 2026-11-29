// Лаба 4, завдання 2 (варіант 10): обмежувач частоти запитів, token bucket (Linux, POSIX Threads)
// Запуск: ./lab4 2 [--check] [--requests N] [--seed S] [--unsafe-runs R] [--sync-runs R] [--out file.csv]
//   --check : малий тест коректності (500000 запитів, два сценарії: без поповнення та з поповненням)
//   інакше  : експеримент швидкодії, N підбирається так, щоб SEQ тривав ~2 с (або задайте --requests)
// Кількість запусків (за таблицею завдання): при K = 4 і 8 UNSAFE - 10 разів, SYNC / SYNC_ALT / LOCAL_REDUCE - по 3; при K = 1, 2 - по 1.
#include "task2_linux.h"
#include "generator_linux.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

using namespace rl;

#ifdef _WIN32
static const char* kOS = "Windows";
#else
static const char* kOS = "Linux";
#endif

static std::string dec(double v) {      // десяткова кома для Excel (укр. локаль)
    char b[64];
    snprintf(b, sizeof b, "%.3f", v);
    for (char* c = b; *c; ++c) if (*c == '.') *c = ',';
    return b;
}
struct Scenario { const char* name; int64_t rate; bool strict; };

// Біти порушених інваріантів (0 = запуск коректний)
enum { F_TOTAL = 1, F_SUM = 2, F_RANGE = 4, F_CONS = 8, F_SEQ = 16 };
static const char* kInvName[] = {
    "allowed+rejected=N", "сума лічильників клієнтів=allowed", "токени 0..capacity",
    "збереження токенів", "allowed=SEQ"};

static std::string bits_text(int bits) {
    std::string s;
    for (int i = 0; i < 5; ++i) if (bits & (1 << i)) { if (!s.empty()) s += "; "; s += kInvName[i]; }
    return s.empty() ? "-" : s;
}

// Виводить один запуск у консоль і CSV. strict: allowed має збігатися з SEQ
// (можливо лише коли результат не залежить від порядку: сценарій без поповнення).
static int report(FILE* f, const char* sc, const Result& r, const Result& seq, bool strict, int run) {
    int bad = 0;
    if (!r.total_ok) bad |= F_TOTAL;
    if (!r.sum_ok) bad |= F_SUM;
    if (r.inst_range_viol || r.final_range_viol) bad |= F_RANGE;
    if (r.conservation_viol) bad |= F_CONS;
    if (strict && r.allowed != seq.allowed) bad |= F_SEQ;
    const bool valid = (bad == 0);
    const long long delta = (long long)r.allowed - (long long)seq.allowed;
    std::string sp = "-", spc = "-";   // sp - для консолі, spc - для CSV (десяткова кома)
    if (valid && r.wall_ms > 0 && r.mode != Mode::SEQ) {
        char b[32]; snprintf(b, sizeof b, "%.2f", seq.wall_ms / r.wall_ms);
        sp = b; spc = dec(seq.wall_ms / r.wall_ms);
    }
    printf("%-13s %2d %3d %11llu %11llu %9lld %-5s %10.2f %10.2f %7.1f %8s\n", mode_name(r.mode), r.K, run,
           (unsigned long long)r.allowed, (unsigned long long)r.rejected, delta, valid ? "OK" : "FAIL",
           r.wall_ms, r.cpu_ms, r.mem_kb / 1024.0, sp.c_str());
    if (!valid) {
        if (bad & F_TOTAL) printf("   !! allowed+rejected=%llu != requests\n", (unsigned long long)(r.allowed + r.rejected));
        if (bad & F_SUM) printf("   !! сума лічильників клієнтів != глобальний allowed\n");
        if (bad & F_RANGE) printf("   !! токени поза 0..capacity (миттєво: %llu, у кінці: %llu)\n",
                                  (unsigned long long)r.inst_range_viol, (unsigned long long)r.final_range_viol);
        if (bad & F_CONS) printf("   !! %llu клієнтів видали більше токенів, ніж було доступно\n", (unsigned long long)r.conservation_viol);
        if (bad & F_SEQ) printf("   !! allowed != SEQ\n");
        printf("   (час цього запуску не враховується в порівнянні швидкодії)\n");
    }
    fprintf(f, "%s;%s;%d;%d;%llu;%llu;%lld;%llu;%llu;%s;%s;%s;%ld;%s\n", sc, mode_name(r.mode), r.K, run,
            (unsigned long long)r.allowed, (unsigned long long)r.rejected, delta,
            (unsigned long long)(r.inst_range_viol + r.final_range_viol), (unsigned long long)r.conservation_viol,
            valid ? "OK" : "FAIL", dec(r.wall_ms).c_str(), dec(r.cpu_ms).c_str(), r.mem_kb, valid ? spc.c_str() : "");
    return bad;
}

struct Agg { int runs = 0, failed = 0, bits = 0; };   // підсумок по парі (режим, K)

int task2_main(int argc, char** argv) {
    bool check = false; uint64_t N = 0, seed = 1010; int unsafe_runs = 10, sync_runs = 3;
    const char* out = "results_task2_linux.csv";
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--check")) check = true;
        else if (!strcmp(argv[i], "--requests") && i + 1 < argc) N = strtoull(argv[++i], nullptr, 10);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc) seed = strtoull(argv[++i], nullptr, 10);
        else if (!strcmp(argv[i], "--unsafe-runs") && i + 1 < argc) unsafe_runs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--sync-runs") && i + 1 < argc) sync_runs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
    }
    const int64_t capacity = 10;
    if (N == 0) {
        if (check) N = 500000;
        else {                                       // підбір обсягу: SEQ ~ 2 с
            const uint64_t pilot = 3000000;
            Params pp{seed, pilot, capacity, 50};
            Result s = run_limiter(Mode::SEQ, 1, pp);
            N = (uint64_t)(2000.0 * pilot / s.wall_ms);
            N = (N / 500000) * 500000; if (N < 500000) N = 500000;
            printf("Підбір обсягу: пілот %llu запитів = %.1f мс -> requests = %llu\n",
                   (unsigned long long)pilot, s.wall_ms, (unsigned long long)N);
        }
    }
    FILE* f = fopen(out, "w");
    if (!f) { perror("fopen"); return 1; }
    std::string sname = out;                         // другий файл: підсумок для таблиці звіту
    if (sname.size() > 4 && sname.substr(sname.size() - 4) == ".csv") sname.resize(sname.size() - 4);
    sname += "_summary.csv";
    FILE* fs = fopen(sname.c_str(), "w");
    if (!fs) { perror("fopen"); return 1; }
    fprintf(f, "scenario;mode;K;run;allowed;rejected;delta_vs_seq;range_viol;conservation_viol;valid;wall_ms;cpu_ms;mem_kb;speedup\n");
    fprintf(fs, "scenario;OS;mode;K;runs;failed;F_percent;violated_invariants\n");

    printf("Набір даних: seed=%llu, clients=%d, requests=%llu, ts=i*%lld мкс + джитер 0..%lld мкс\n",
           (unsigned long long)seed, kClients, (unsigned long long)N, (long long)kStepUs, (long long)kStepUs - 1);
    printf("Контрольна сума набору (FNV-1a над (client, ts)): 0x%016llx\n", (unsigned long long)dataset_checksum(seed, N));
    printf("Token bucket: capacity=%lld токенів, початково повне; модель часу: мітки запитів, без sleep\n\n", (long long)capacity);

    std::vector<Scenario> scs;
    if (check) { scs.push_back({"check_no_refill", 0, true}); scs.push_back({"check_refill_50", 50, false}); }
    else scs.push_back({"perf_refill_50", 50, false});

    const int Ks[] = {1, 2, 4, 8};
    const Mode modes[] = {Mode::UNSAFE, Mode::SYNC, Mode::SYNC_ALT, Mode::LOCAL_REDUCE};
    for (const Scenario& sc : scs) {
        Params p{seed, N, capacity, sc.rate};
        Agg agg[5][4];                               // [режим][індекс K]
        printf("=== Сценарій %s: rate=%lld токенів/с на клієнта, порівняння з SEQ: %s ===\n", sc.name, (long long)sc.rate,
               sc.strict ? "точне (allowed == SEQ)" : "лише інваріанти (allowed може трохи відрізнятись через порядок)");
        printf("%-13s %2s %3s %11s %11s %9s %-5s %10s %10s %7s %8s\n", "mode", "K", "run", "allowed", "rejected",
               "d_seq", "valid", "wall_ms", "cpu_ms", "mem_MB", "speedup");
        Result seq = run_limiter(Mode::SEQ, 1, p);
        report(f, sc.name, seq, seq, sc.strict, 1);
        if (!check && (seq.wall_ms < 1000 || seq.wall_ms > 5000))
            printf("   !! SEQ = %.0f мс поза діапазоном 1-5 с: змініть --requests\n", seq.wall_ms);
        for (int ki = 0; ki < 4; ++ki) for (Mode m : modes) {
            const int K = Ks[ki];
            int runs = (K >= 4) ? (m == Mode::UNSAFE ? unsafe_runs : sync_runs) : 1;
            Agg& a = agg[(int)m][ki];
            for (int r = 1; r <= runs; ++r) {
                int bad = report(f, sc.name, run_limiter(m, K, p), seq, sc.strict, r);
                ++a.runs; if (bad) { ++a.failed; a.bits |= bad; }
            }
        }
        // Підсумок для таблиці звіту (K = 4 і 8)
        printf("\nПідсумок (%s):\n%-8s %-13s %2s %5s %7s %7s  %s\n", sc.name, "OS", "mode", "K", "runs", "failed", "F,%", "порушені інваріанти");
        for (Mode m : modes) for (int ki = 2; ki < 4; ++ki) {
            const Agg& a = agg[(int)m][ki];
            double F = a.runs ? 100.0 * a.failed / a.runs : 0.0;
            printf("%-8s %-13s %2d %5d %7d %7.1f  %s\n", kOS, mode_name(m), Ks[ki], a.runs, a.failed, F, bits_text(a.bits).c_str());
            fprintf(fs, "%s;%s;%s;%d;%d;%d;%s;%s\n", sc.name, kOS, mode_name(m), Ks[ki], a.runs, a.failed, dec(F).c_str(), bits_text(a.bits).c_str());
        }
        printf("\n");
    }
    if (fclose(f) != 0 || fclose(fs) != 0) { perror("fclose"); return 1; }
    printf("CSV: %s, %s\n", out, sname.c_str());
    return 0;
}