import csv, statistics as st

def load(path):
    rows = []
    with open(path, encoding="utf-8-sig") as f:
        for r in csv.DictReader(f, delimiter=";"):
            rows.append(dict(mode=r["mode"], K=int(r["K"]), exp=int(r["expected"]),
                             act=int(r["actual"]), lost=int(r["lost"]),
                             t=float(r["wall_ms"].replace(",", "."))))
    return rows

def table(os_name, rows):
    stats = {}
    for mode in ["UNSAFE", "LOCK", "ATOMIC", "LOCAL_REDUCE"]:
        for K in [1, 2, 4, 8]:
            g = [r for r in rows if r["mode"] == mode and r["K"] == K]
            if not g: continue
            a = [r["act"] for r in g]; l = [r["lost"] for r in g]; t = [r["t"] for r in g]
            if len(g) > 1:
                got = f'{int(st.median(a))} ({min(a)}…{max(a)})'
                stats[(mode, K)] = (min(l), max(l), len(g), sum(1 for x in l if x > 0), 100 * st.median(l) / g[0]["exp"])
            else:
                got = str(a[0])
            print(f'{os_name} | {mode} | {K} | {g[0]["exp"]} | {got} | {int(st.median(l))} | {st.median(t):.1f}')
    return stats

for name, path in [("Windows", "results_task1_win.csv"), ("Linux", "results_task1_linux.csv")]:
    s = table(name, load(path))
    print(f"\n{name}: UNSAFE (втрати мін…макс, запусків, з помилкою, частка втрат медіани %)")
    for k, v in s.items(): print(k, v)
    print()