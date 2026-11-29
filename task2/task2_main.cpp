// Лаба 4, завдання 2 (варіант 10): обмежувач частоти запитів, token bucket (Linux, POSIX Threads)
// Запуск: ./lab4 3            - експеримент 1 (коректність, те саме що ./lab4 2 --check)
//         ./lab4 2            - експеримент 2 (продуктивність, закон Амдала)
// Опції: --requests N, --seed S, --unsafe-runs R, --sync-runs R, --L n (кількість логічних процесорів),
//        --target-ms T (бажаний час SEQ, мс), --out file.csv
#include "task2_linux.h"
#include "generator_linux.h"
#include "metrics_linux.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <thread>
#include <vector>

using namespace rl;

#ifdef _WIN32
static const char* kOS = "Windows";
#else
static const char* kOS = "Linux";
#endif

static std::string dec(double v, int digits = 3) {   // десяткова кома для Excel (укр. локаль)
    char b[64];
    snprintf(b, sizeof b, "%.*f", digits, v);
    for (char* c = b; *c; ++c) if (*c == '.') *c = ',';
    return b;
}
static std::string csv_summary_name(const char* out) {
    std::string s = out;
    if (s.size() > 4 && s.substr(s.size() - 4) == ".csv") s.resize(s.size() - 4);
    return s + "_summary.csv";
}
static void print_env(int L) {
#if defined(_MSC_VER)
    printf("Компілятор: MSVC %d, _MSVC_LANG=%ld", (int)_MSC_VER, (long)_MSVC_LANG);
#ifdef _DEBUG
    printf("\n!! УВАГА: це Debug-збірка, для вимірювань потрібна Release x64 (/O2)");
#endif
#else
    printf("Компілятор: GCC/Clang %s, __cplusplus=%ld, оптимізація: %s", __VERSION__, (long)__cplusplus,
#ifdef __OPTIMIZE__
           "увімкнена");
#else
           "ВИМКНЕНА (потрібно -O2)");
#endif
#endif
    printf("\nОС: %s, розрядність: %d-біт, логічних процесорів L = %d\n", kOS, (int)(sizeof(void*) * 8), L);
}
static double median(std::vector<double> v) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    size_t n = v.size();
    return (n % 2) ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}
static void print_dataset(const Dataset& ds, uint64_t seed, double gen_ms) {
    printf("Набір даних: seed=%llu, clients=%d, requests=%llu, ts=i*%lld мкс + джитер 0..%lld мкс\n",
           (unsigned long long)seed, kClients, (unsigned long long)ds.n, (long long)kStepUs, (long long)kStepUs - 1);
    printf("Контрольна сума набору (FNV-1a над (client, ts)): 0x%016llx\n", (unsigned long long)dataset_checksum(ds));
    printf("Генерація набору (не входить у вимірювання): %.0f мс, у пам'яті %.1f МБ\n", gen_ms, ds.n * 2 / 1048576.0);
    printf("Token bucket: capacity=10 токенів, початково повне; модель часу: мітки запитів, без sleep\n\n");
}

// ======================= Експеримент 1: коректність =======================
struct Scenario { const char* name; int64_t rate; bool strict; };
enum { F_TOTAL = 1, F_SUM = 2, F_RANGE = 4, F_CONS = 8, F_SEQ = 16 };   // біти порушених інваріантів
static const char* kInvName[] = {"allowed+rejected=N", "сума лічильників клієнтів=allowed", "токени 0..capacity",
                                 "збереження токенів", "allowed=SEQ"};
static std::string bits_text(int bits) {
    std::string s;
    for (int i = 0; i < 5; ++i) if (bits & (1 << i)) { if (!s.empty()) s += "; "; s += kInvName[i]; }
    return s.empty() ? "-" : s;
}
// Один запуск у консоль і CSV. strict: allowed має збігатися з SEQ (без поповнення результат не залежить від порядку).
static int report(FILE* f, const char* sc, const Result& r, const Result& seq, bool strict, int run) {
    int bad = 0;
    if (!r.total_ok) bad |= F_TOTAL;
    if (!r.sum_ok) bad |= F_SUM;
    if (r.inst_range_viol || r.final_range_viol) bad |= F_RANGE;
    if (r.conservation_viol) bad |= F_CONS;
    if (strict && r.allowed != seq.allowed) bad |= F_SEQ;
    const bool valid = (bad == 0);
    const long long delta = (long long)r.allowed - (long long)seq.allowed;
    printf("%-13s %2d %3d %11llu %11llu %9lld %-5s %10.2f %10.2f %7.1f\n", mode_name(r.mode), r.K, run,
           (unsigned long long)r.allowed, (unsigned long long)r.rejected, delta, valid ? "OK" : "FAIL",
           r.wall_ms, r.cpu_ms, r.mem_kb / 1024.0);
    if (!valid) {
        if (bad & F_TOTAL) printf("   !! allowed+rejected=%llu != requests\n", (unsigned long long)(r.allowed + r.rejected));
        if (bad & F_SUM) printf("   !! сума лічильників клієнтів != глобальний allowed\n");
        if (bad & F_RANGE) printf("   !! токени поза 0..capacity (миттєво: %llu, у кінці: %llu)\n",
                                  (unsigned long long)r.inst_range_viol, (unsigned long long)r.final_range_viol);
        if (bad & F_CONS) printf("   !! %llu клієнтів видали більше токенів, ніж було доступно\n", (unsigned long long)r.conservation_viol);
        if (bad & F_SEQ) printf("   !! allowed != SEQ (Rref)\n");
    }
    fprintf(f, "%s;%s;%d;%d;%llu;%llu;%lld;%llu;%llu;%s;%s;%s;%ld\n", sc, mode_name(r.mode), r.K, run,
            (unsigned long long)r.allowed, (unsigned long long)r.rejected, delta,
            (unsigned long long)(r.inst_range_viol + r.final_range_viol), (unsigned long long)r.conservation_viol,
            valid ? "OK" : "FAIL", dec(r.wall_ms).c_str(), dec(r.cpu_ms).c_str(), r.mem_kb);
    return bad;
}
struct Agg { int runs = 0, failed = 0, bits = 0; };

static int run_check(uint64_t seed, uint64_t N, int unsafe_runs, int sync_runs, const char* out) {
    const int64_t capacity = 10;
    if (N == 0) N = 500000;
    FILE* f = fopen(out, "w");
    if (!f) { perror("fopen"); return 1; }
    std::string sname = csv_summary_name(out);
    FILE* fs = fopen(sname.c_str(), "w");
    if (!fs) { perror("fopen"); return 1; }
    fprintf(f, "scenario;mode;K;run;allowed;rejected;delta_vs_Rref;range_viol;conservation_viol;valid;wall_ms;cpu_ms;mem_kb\n");
    fprintf(fs, "scenario;OS;mode;K;runs;failed;F_percent;violated_invariants\n");

    double g0 = wall_now_ms();
    Dataset ds; build_dataset(ds, seed, N);
    print_dataset(ds, seed, wall_now_ms() - g0);

    std::vector<Scenario> scs = {{"check_no_refill", 0, true}, {"check_refill_50", 50, false}};
    const int Ks[] = {1, 2, 4, 8};
    const Mode modes[] = {Mode::UNSAFE, Mode::SYNC, Mode::SYNC_ALT, Mode::LOCAL_REDUCE};
    for (const Scenario& sc : scs) {
        Params p{seed, N, capacity, sc.rate};
        Agg agg[5][4];
        printf("=== Експеримент 1, сценарій %s: rate=%lld токенів/с на клієнта, порівняння з Rref (SEQ): %s ===\n",
               sc.name, (long long)sc.rate, sc.strict ? "точне (allowed == Rref)" : "лише інваріанти (allowed може трохи відрізнятись через порядок)");
        printf("%-13s %2s %3s %11s %11s %9s %-5s %10s %10s %7s\n", "mode", "K", "run", "allowed", "rejected",
               "d_Rref", "valid", "wall_ms", "cpu_ms", "mem_MB");
        Result seq = run_limiter(Mode::SEQ, 1, p, ds);       // еталон Rref
        report(f, sc.name, seq, seq, sc.strict, 1);
        for (int ki = 0; ki < 4; ++ki) for (Mode m : modes) {
            const int K = Ks[ki];
            int runs = (K >= 4) ? (m == Mode::UNSAFE ? unsafe_runs : sync_runs) : 1;
            Agg& a = agg[(int)m][ki];
            for (int r = 1; r <= runs; ++r) {
                int bad = report(f, sc.name, run_limiter(m, K, p, ds), seq, sc.strict, r);
                ++a.runs; if (bad) { ++a.failed; a.bits |= bad; }
            }
        }
        printf("\nПідсумок (%s):\n%-8s %-13s %2s %5s %7s %7s  %s\n", sc.name, "OS", "mode", "K", "runs", "failed", "F,%", "порушені інваріанти");
        for (Mode m : modes) for (int ki = 2; ki < 4; ++ki) {
            const Agg& a = agg[(int)m][ki];
            double F = a.runs ? 100.0 * a.failed / a.runs : 0.0;
            printf("%-8s %-13s %2d %5d %7d %7.1f  %s\n", kOS, mode_name(m), Ks[ki], a.runs, a.failed, F, bits_text(a.bits).c_str());
            fprintf(fs, "%s;%s;%s;%d;%d;%d;%s;%s\n", sc.name, kOS, mode_name(m), Ks[ki], a.runs, a.failed, dec(F, 1).c_str(), bits_text(a.bits).c_str());
        }
        printf("\n");
    }
    if (fclose(f) != 0 || fclose(fs) != 0) { perror("fclose"); return 1; }
    printf("CSV: %s, %s\n", out, sname.c_str());
    return 0;
}

// ======================= Експеримент 2: продуктивність і закон Амдала =======================
static int run_scale(uint64_t seed, uint64_t N, int L, double target_ms, const char* out) {
    const int64_t capacity = 10, rate = 50;
    const int kRuns = 5;                 // вимірюваних запусків (плюс 1 прогрівальний)
    const double kSignificant = 0.05;    // покращення менше 5% вважаємо незначним
    if (N == 0) {                        // підбір обсягу: SEQ ~ target_ms
        const uint64_t pilot = 3000000;
        Dataset pd; build_dataset(pd, seed, pilot);
        Params pp{seed, pilot, capacity, rate};
        run_limiter(Mode::SEQ, 1, pp, pd);                // прогрів
        Result s = run_limiter(Mode::SEQ, 1, pp, pd);
        N = (uint64_t)(target_ms * pilot / s.wall_ms);
        N = (N / 500000) * 500000; if (N < 500000) N = 500000;
        printf("Підбір обсягу: пілот %llu запитів = %.1f мс -> requests = %llu\n",
               (unsigned long long)pilot, s.wall_ms, (unsigned long long)N);
    }
    double g0 = wall_now_ms();
    Dataset ds; build_dataset(ds, seed, N);
    print_dataset(ds, seed, wall_now_ms() - g0);

    std::vector<int> Ns;                 // 1, 2, 4, ... до найменшого степеня двійки >= 2L
    for (int n = 1;; n *= 2) { Ns.push_back(n); if (n >= 2 * L) break; }
    printf("N = "); for (int n : Ns) printf("%d ", n);
    printf("(L = %d; N > L - oversubscription)\n", L);
    printf("Кожна конфігурація: 1 прогрівальний запуск + %d вимірюваних. Стежте за навантаженням CPU у Диспетчері завдань / htop.\n\n", kRuns);

    FILE* f = fopen(out, "w");
    if (!f) { perror("fopen"); return 1; }
    std::string sname = csv_summary_name(out);
    FILE* fs = fopen(sname.c_str(), "w");
    if (!fs) { perror("fopen"); return 1; }
    fprintf(f, "mechanism;N;run;wall_ms;cpu_ms;work_ms;mem_kb;valid;allowed\n");
    fprintf(fs, "mechanism;N;T_N_ms;T_min_ms;T_max_ms;spread_pct;cpu_median_ms;peak_mem_kb;S_exp;E_pct;P;S_A;oversubscription;N_best\n");

    Params p{seed, N, capacity, rate};

    // --- Послідовний еталон Tseq ---
    printf("[SEQ] прогрів...\n"); fflush(stdout);
    run_limiter(Mode::SEQ, 1, p, ds);
    std::vector<double> sw, sc; long smem = 0;
    for (int r = 1; r <= kRuns; ++r) {
        printf("[SEQ] запуск %d/%d\n", r, kRuns); fflush(stdout);
        Result x = run_limiter(Mode::SEQ, 1, p, ds);
        fprintf(f, "SEQ;1;%d;%s;%s;%s;%ld;%s;%llu\n", r, dec(x.wall_ms).c_str(), dec(x.cpu_ms).c_str(), dec(x.work_ms).c_str(),
                x.mem_kb, x.inv_ok ? "OK" : "FAIL", (unsigned long long)x.allowed);
        if (!x.inv_ok) { printf("!! SEQ порушив інваріанти\n"); continue; }
        sw.push_back(x.wall_ms); sc.push_back(x.cpu_ms); smem = std::max(smem, x.mem_kb);
    }
    double Tseq = median(sw);
    printf("\nTseq (медіана) = %.2f мс, CPU = %.2f мс, пік пам'яті = %.1f МБ\n", Tseq, median(sc), smem / 1024.0);
    if (Tseq < 1000 || Tseq > 5000) printf("!! Tseq поза діапазоном 1-5 с: змініть --target-ms або --requests\n");
    printf("\n");
    fprintf(fs, "SEQ;1;%s;%s;%s;%s;%s;%ld;1;100;;;;\n", dec(Tseq).c_str(), dec(*std::min_element(sw.begin(), sw.end())).c_str(),
            dec(*std::max_element(sw.begin(), sw.end())).c_str(), dec(100.0 * (*std::max_element(sw.begin(), sw.end()) - *std::min_element(sw.begin(), sw.end())) / Tseq, 1).c_str(),
            dec(median(sc)).c_str(), smem);

    // --- Коректні паралельні реалізації ---
    const Mode mechs[] = {Mode::SYNC, Mode::SYNC_ALT, Mode::LOCAL_REDUCE};
    for (Mode m : mechs) {
        std::vector<int> nn; std::vector<double> T, Tmin, Tmax, Tcpu; std::vector<long> Mem;
        std::vector<double> serial1, work1;      // для N = 1: Tserial і Twork
        for (int N_thr : Ns) {
            printf("[%s] N=%d: прогрів...\n", mode_name(m), N_thr); fflush(stdout);
            run_limiter(m, N_thr, p, ds);
            std::vector<double> w, c; long mem = 0;
            for (int r = 1; r <= kRuns; ++r) {
                printf("[%s] N=%d: запуск %d/%d\n", mode_name(m), N_thr, r, kRuns); fflush(stdout);
                Result x = run_limiter(m, N_thr, p, ds);
                fprintf(f, "%s;%d;%d;%s;%s;%s;%ld;%s;%llu\n", mode_name(m), N_thr, r, dec(x.wall_ms).c_str(), dec(x.cpu_ms).c_str(),
                        dec(x.work_ms).c_str(), x.mem_kb, x.inv_ok ? "OK" : "FAIL", (unsigned long long)x.allowed);
                if (!x.inv_ok) { printf("!! запуск порушив інваріанти, виключено з вимірювань\n"); continue; }
                w.push_back(x.wall_ms); c.push_back(x.cpu_ms); mem = std::max(mem, x.mem_kb);
                if (N_thr == 1) { work1.push_back(x.work_ms); serial1.push_back(x.wall_ms - x.work_ms); }
            }
            if (w.empty()) { printf("!! для N=%d немає коректних запусків\n", N_thr); continue; }
            nn.push_back(N_thr); T.push_back(median(w)); Tcpu.push_back(median(c)); Mem.push_back(mem);
            Tmin.push_back(*std::min_element(w.begin(), w.end())); Tmax.push_back(*std::max_element(w.begin(), w.end()));
        }
        if (nn.empty() || nn[0] != 1) { printf("!! немає T1 для %s\n", mode_name(m)); continue; }
        const double T1 = T[0];
        const double Tw = median(work1), Ts = median(serial1);
        const double P = Tw / (Ts + Tw);
        int best = (int)nn.size() - 1;           // Nbest: найменше N, після якого покращення < 5% або час росте
        for (size_t i = 0; i + 1 < nn.size(); ++i) if (T[i + 1] > (1.0 - kSignificant) * T[i]) { best = (int)i; break; }

        printf("\n=== %s: T1 = %.2f мс (T1/Tseq = %.3f), Tserial = %.3f мс, Twork = %.2f мс, P = %.5f ===\n",
               mode_name(m), T1, T1 / Tseq, Ts, Tw, P);
        printf("%4s %10s %10s %10s %8s %10s %8s %8s %7s %8s  %s\n", "N", "T_N,мс", "min", "max", "розкид%", "CPU,мс", "mem_MB", "S_exp", "E,%", "S_A", "");
        for (size_t i = 0; i < nn.size(); ++i) {
            int n = nn[i];
            double S = T1 / T[i], E = 100.0 * S / n, SA = 1.0 / ((1.0 - P) + P / n);
            double spread = 100.0 * (Tmax[i] - Tmin[i]) / T[i];
            printf("%4d %10.2f %10.2f %10.2f %8.1f %10.2f %8.1f %8.3f %7.1f %8.3f  %s%s\n", n, T[i], Tmin[i], Tmax[i], spread, Tcpu[i],
                   Mem[i] / 1024.0, S, E, SA, n > L ? "oversubscription " : "", (int)i == best ? "<- Nbest" : "");
            fprintf(fs, "%s;%d;%s;%s;%s;%s;%s;%ld;%s;%s;%s;%s;%s;%s\n", mode_name(m), n, dec(T[i]).c_str(), dec(Tmin[i]).c_str(),
                    dec(Tmax[i]).c_str(), dec(spread, 1).c_str(), dec(Tcpu[i]).c_str(), Mem[i], dec(S, 4).c_str(), dec(E, 2).c_str(),
                    dec(P, 6).c_str(), dec(SA, 4).c_str(), n > L ? "yes" : "no", (int)i == best ? "Nbest" : "");
        }
        printf("\n");
    }
    printf("Незначним покращенням вважається зменшення медіанного часу менше ніж на %.0f%%.\n", kSignificant * 100);
    if (fclose(f) != 0 || fclose(fs) != 0) { perror("fclose"); return 1; }
    printf("CSV: %s, %s\n", out, sname.c_str());
    return 0;
}

int task2_main(int argc, char** argv) {
    bool check = false; uint64_t N = 0, seed = 1010; int unsafe_runs = 10, sync_runs = 3, L = 0; double target_ms = 1200;
    const char* out = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--check")) check = true;
        else if (!strcmp(argv[i], "--requests") && i + 1 < argc) N = strtoull(argv[++i], nullptr, 10);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc) seed = strtoull(argv[++i], nullptr, 10);
        else if (!strcmp(argv[i], "--unsafe-runs") && i + 1 < argc) unsafe_runs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--sync-runs") && i + 1 < argc) sync_runs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--L") && i + 1 < argc) L = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--target-ms") && i + 1 < argc) target_ms = atof(argv[++i]);
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
    }
    if (L <= 0) L = (int)std::thread::hardware_concurrency();
    if (L <= 0) L = 1;
    print_env(L);
    if (check) return run_check(seed, N, unsafe_runs, sync_runs, out ? out : "results_exp1_linux.csv");
    return run_scale(seed, N, L, target_ms, out ? out : "results_exp2_linux.csv");
}