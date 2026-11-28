"""Recompute every simulated number of Grid2Belt.tex (R1) from the Shlomo6 rerun, side by side with the 2025 archive.

Usage: python analyze_rerun.py [output folder, default rerun_shlomo6/analysis]
Writes report.json and the LaTeX rows of Tables 2 and 3 (old = archive, new = rerun), and prints the
warm-up window check, the exact speed gains and the table cells that changed.
"""
import csv, math, re, sys, json
from pathlib import Path
from statistics import mean, median, NormalDist, correlation, stdev

SIM = Path(__file__).resolve().parent
R1 = SIM.parent
RES = SIM / "rerun_shlomo6"
ARCH = R1.parents[1] / "Experiment_April2024_Funnels" / "results NEW.csv"
OUT = Path(sys.argv[1]) if len(sys.argv) > 1 else RES / "analysis"
OUT.mkdir(parents=True, exist_ok=True)

# ---------- factorial: archive rows in job order ----------
with open(ARCH, newline="", encoding="utf-8-sig") as f:
    rows = [r for r in csv.reader(f) if r and r[0].strip() and not r[0].startswith("file")]
fact_old = [r for r in rows if not (len(r) > 24 and r[24].strip()[:1].isalpha())]
assert len(fact_old) == 530

def read_new(path):
    with open(path, newline="") as f:
        rr = list(csv.reader(f))
    h = rr[0]; r = rr[1]
    d = dict(zip(h[:27], r[:27]))
    d["blocks"] = [float(x) for x in r[27:] if x.strip()]
    return d

def key_of(name, padded, rate):
    m = re.fullmatch(r"(?:layouts/)?(\d+)X(\d+)_In\d+(S|SN)_F(\d+)_Z(\d+)\.txt", name)
    W, D, side, belts, width = m.groups()
    return (int(W) - 2, int(D) - 2), ("a" if side == "S" else "b"), int(belts), int(width), int(rate)

old_cfg, new_cfg, pairs = {}, {}, []
for k, r in enumerate(fact_old, start=1):
    n = read_new(RES / "results" / "factorial" / f"F{k:03d}.csv")
    assert n["file name"].endswith(r[0]) and n["T"] == r[3] and n["seed"] == r[4] and n["buffer exit rate"] == r[8]
    assert n["audit"] == "ok"
    T = int(r[3])
    grid, lay, belts, width, rate = key_of(r[0], None, r[8])
    allowed = (4, 6, 8) if grid[0] * grid[1] < 2000 else (6, 8, 10)
    o = dict(left=int(r[11]), entered=int(r[10]), T=T)
    nn = dict(left=int(n["number left"]), entered=int(n["number entered"]), T=T,
              flow=float(n["mean flow time"]), simtime=int(n["simulation time"]), warmup=int(n["warmup"]),
              cool=int(n["cool down"]), blocks=n["blocks"])
    pairs.append((r[0], rate, o, nn))
    if belts in allowed and r[7] == "0":
        key = (grid, lay, belts, width, rate)
        assert key not in new_cfg
        old_cfg[key] = o; new_cfg[key] = nn

rep = {}
same_adm = sum(o["entered"] == n["entered"] for _, _, o, n in pairs)
rep["factorial runs"] = len(pairs)
rep["factorial runs with identical admissions old vs new"] = same_adm
diffs = [abs(n["left"] - o["left"]) / n["T"] for _, _, o, n in pairs]
rep["|new exit - archived exit| items/s: median, max"] = (round(median(diffs), 4), round(max(diffs), 4))
rep["table configurations"] = len(new_cfg)
ad = [abs(n["entered"] - n["left"]) / n["T"] for n in new_cfg.values()]
rep["new runs |admission - departure| over table configs: median, max"] = (round(median(ad), 4), round(max(ad), 4))

def rate(cfg, key):
    c = cfg.get(key)
    return None if c is None else c["left"] / c["T"]

SMALL = [(20, 60), (30, 40), (34, 34), (40, 30)]
LARGE = [(40, 120), (60, 80), (69, 69), (80, 60)]
ROWS = [(1, 1), (2, 1), (2, 2), (3, 1), (3, 2), (3, 3), (4, 1), (4, 2), (4, 3), (4, 4)]
SPEED = {1: "0.5", 2: "1.0", 3: "1.5", 4: "2.0"}

def table_cells(cfg, grids, belts_list):
    cells = {}
    for lay in "ab":
        for belts in belts_list:
            vals = {(g, w, s): rate(cfg, (g, lay, belts, w, s)) for g in grids for (w, s) in ROWS}
            rounded = {k: (None if v is None else round(v + 1e-9, 1)) for k, v in vals.items()}
            best = max(v for v in rounded.values() if v is not None)
            colbest = {g: max(rounded[(g, w, s)] for (w, s) in ROWS if rounded[(g, w, s)] is not None) for g in grids}
            for k, v in rounded.items():
                g = k[0]
                cells[(lay, belts) + k] = (v, v is not None and v == best, v is not None and v == colbest[g], vals[k])
    return cells

def fmt(cell):
    v, und, bold, _ = cell
    if v is None:
        return "-"
    s = f"{v:.1f}"
    if bold: s = f"\\textbf{{{s}}}"
    if und: s = f"\\underline{{{s}}}"
    return s

def latex_rows(cells, grids, belts_list):
    lines = []
    for lay in "ab":
        prev_w = None
        for i, (w, s) in enumerate(ROWS):
            first = (lay if i == 0 else "")
            wcol = str(w) if w != prev_w else ""
            vals = [fmt(cells[(lay, b, g, w, s)]) for b in belts_list for g in grids]
            line = f" {first}&{wcol}& ${SPEED[s]}$& " + "& ".join(vals)
            last_of_width = (i + 1 == len(ROWS)) or ROWS[i + 1][0] != w
            if i + 1 == len(ROWS):
                line += "\\\\ " + ("\\midrule" if lay == "a" else "\\bottomrule")
            elif last_of_width:
                line += "\\\\\\cmidrule{2-15}"
            else:
                line += "\\\\"
            lines.append(line)
            prev_w = w
    return lines

tab = {}
for name, grids, bl in (("1200", SMALL, (4, 6, 8)), ("4800", LARGE, (6, 8, 10))):
    co = table_cells(old_cfg, grids, bl); cn = table_cells(new_cfg, grids, bl)
    tab[name] = (co, cn, grids, bl)
    (OUT / f"table_{name}_old_rows.tex").write_text("\n".join(latex_rows(co, grids, bl)) + "\n", encoding="utf-8")
    (OUT / f"table_{name}_new_rows.tex").write_text("\n".join(latex_rows(cn, grids, bl)) + "\n", encoding="utf-8")
    changes = []
    for k in cn:
        if fmt(co[k]) != fmt(cn[k]):
            changes.append((k, fmt(co[k]), fmt(cn[k])))
    rep[f"table {name}: cells whose value or marking changed"] = len(changes)
    rep[f"table {name}: changed values"] = [(k, co[k][0], cn[k][0]) for k in cn if co[k][0] != cn[k][0]]
    rep[f"table {name}: marking-only changes"] = [(k, a, b) for k, a, b in changes if co[k][0] == cn[k][0]]

def r1(cfg, g, lay, b, w, s):
    v = rate(cfg, (g, lay, b, w, s)); return None if v is None else round(v + 1e-9, 1)

for label, cfg in (("old", old_cfg), ("new", new_cfg)):
    t = {}
    allv = [(rate(cfg, k), k) for k in cfg if k[0] in LARGE]
    t["max 4800"] = max(allv)
    t["max 1200"] = max((rate(cfg, k), k) for k in cfg if k[0] in SMALL)
    wins = [rate(cfg, k) - rate(cfg, (k[0], "b") + k[2:]) for k in cfg if k[1] == "a" and (k[0], "b") + k[2:] in cfg]
    t["layout pairs, a wins, b wins, ties (exact counts)"] = (len(wins), sum(x > 0 for x in wins), sum(x < 0 for x in wins), sum(x == 0 for x in wins))
    g = (40, 120)
    t["40x120 8b F4 speed 0.5->2.0 (a)"] = (r1(cfg, g, "a", 8, 4, 1), r1(cfg, g, "a", 8, 4, 4))
    t["40x120 8b F4 speed 0.5->2.0 (b)"] = (r1(cfg, g, "b", 8, 4, 1), r1(cfg, g, "b", 8, 4, 4))
    t["fig slow (0.5): width 1..4 x belts 6,8,10"] = [[r1(cfg, g, "a", b, w, 1) for b in (6, 8, 10)] for w in (1, 2, 3, 4)]
    t["fig fast (max usable speed): width 1..4 x belts 6,8,10"] = [[r1(cfg, g, "a", b, w, w) for b in (6, 8, 10)] for w in (1, 2, 3, 4)]
    t["fig speed (F4): speed 1..4 x belts 6,8,10"] = [[r1(cfg, g, "a", b, 4, s) for b in (6, 8, 10)] for s in (1, 2, 3, 4)]
    t["speed gains 8b F4: 0.5->1.0, 1.5->2.0 (from rounded)"] = (round(r1(cfg, g, "a", 8, 4, 2) - r1(cfg, g, "a", 8, 4, 1), 1), round(r1(cfg, g, "a", 8, 4, 4) - r1(cfg, g, "a", 8, 4, 3), 1))
    t["60x80 10b F4 1.5 vs 2.0"] = (r1(cfg, (60, 80), "a", 10, 4, 3), r1(cfg, (60, 80), "a", 10, 4, 4))
    t["fig grid size 30x40 / 60x80, 6b F4, speed 1..4"] = ([r1(cfg, (30, 40), "a", 6, 4, s) for s in (1, 2, 3, 4)], [r1(cfg, (60, 80), "a", 6, 4, s) for s in (1, 2, 3, 4)])
    t["40x120 8b F4 0.5 m/s (slow uniform ref)"] = r1(cfg, g, "a", 8, 4, 1)
    # speed declines in Table 3 (rounded), any belts/width
    dec = []
    for k in cfg:
        if k[0] in LARGE and k[4] > 1 and (k[0], k[1], k[2], k[3], k[4] - 1) in cfg:
            a, b = r1(cfg, *k[:4], k[4] - 1), r1(cfg, *k)
            if b < a: dec.append((k, a, b))
    t["Table 3 cells lower than the next slower speed"] = dec
    rep[f"text numbers ({label})"] = t

# ---------- demand (Table 4) ----------
def lrse(values, lags):
    n = len(values); a = mean(values); res = [v - a for v in values]
    var = sum(d * d for d in res) / n
    for lag in range(1, lags + 1):
        var += 2 * (1 - lag / (lags + 1)) * sum(x * y for x, y in zip(res[lag:], res)) / n
    return math.sqrt(var / n)

profiles = ["uniform"] + [f"discrete{g}" for g in (5, 10, 15, 20, 25)] + [f"discrete{g}rev" for g in (5, 10, 15, 20, 25)]
z95 = NormalDist().inv_cdf(0.975); zj = NormalDist().inv_cdf(1 - 0.05 / 6)
dem = {}
for k, p in enumerate(profiles, start=1):
    d = read_new(RES / "results" / "demand" / f"D{k:02d}.csv")
    assert d["distribution type"] == p and d["audit"] == "ok"
    rates = [b / 100 for b in d["blocks"]]
    assert len(rates) == 200 and abs(sum(d["blocks"]) - int(d["number left"])) < 1e-6
    dem[p] = dict(mean=mean(rates), hw=z95 * lrse(rates, 10), adm=int(d["number entered"]) / 20000,
                  lag1=correlation(rates[:-1], rates[1:]), rates=rates)
rep["demand table (profile: mean, half-width, admissions/s, lag1)"] = {p: (round(v["mean"], 2), round(v["hw"], 2), round(v["adm"], 4), round(v["lag1"], 2)) for p, v in dem.items()}
rep["demand lag1 range"] = (round(min(v["lag1"] for v in dem.values()), 2), round(max(v["lag1"] for v in dem.values()), 2))
rep["demand max |adm - dep|"] = round(max(abs(v["adm"] - v["mean"]) for v in dem.values()), 3)
skew = [v["mean"] for p, v in dem.items() if p != "uniform"]
rep["demand skewed range"] = (round(min(skew), 2), round(max(skew), 2))
for p in ("discrete25", "discrete25rev"):
    u, s = dem["uniform"], dem[p]
    diff = s["mean"] - u["mean"]
    rad = zj * (lrse(u["rates"], 10) + lrse(s["rates"], 10))
    # paired alternative: common random numbers make the block differences a natural paired series
    dser = [a - b for a, b in zip(s["rates"], u["rates"])]
    rep[f"demand {p} - uniform: diff, Bonferroni-endpoint interval, paired-series 95% interval"] = (
        round(diff, 2), (round(diff - rad, 2), round(diff + rad, 2)),
        (round(diff - z95 * lrse(dser, 10), 3), round(diff + z95 * lrse(dser, 10), 3)))

# ---------- slow belt ----------
sb = {"uniform": [], "discrete25": [], "discrete25rev": []}
k = 0
for seed in range(1, 7):
    for p in ("uniform", "discrete25", "discrete25rev"):
        k += 1
        d = read_new(RES / "results" / "slowbelt" / f"S{k:02d}.csv")
        assert d["distribution type"] == p and d["seed"] == str(seed) and d["audit"] == "ok"
        audit = [l.split(",") for l in (RES / "logs" / f"S{k:02d}.log").read_text().splitlines() if l.startswith("AUDIT")]
        used = [int(a[2]) for a in audit]
        assert sum(used) == int(d["number left"])
        sb[p].append(dict(th=int(d["number left"]) / 2000, busiest=max(used) / 2000, adm=int(d["number entered"]) / 2000))
tq = 2.5705818366147395  # t_{0.975, 5}
srep = {}
for p, v in sb.items():
    srep[p] = dict(th=round(mean(x["th"] for x in v), 3), busiest=round(100 * mean(x["busiest"] for x in v), 1),
                   per_seed=[round(x["th"], 4) for x in v])
    if p != "uniform":
        dd = [a["th"] - b["th"] for a, b in zip(v, sb["uniform"])]
        h = tq * stdev(dd) / math.sqrt(6)
        srep[p]["diff"] = (round(mean(dd), 3), round(mean(dd) - h, 3), round(mean(dd) + h, 3))
rep["slow belt"] = srep
tal = list(csv.DictReader(open(R1 / "slow_belt_results.csv")))
rep["slow belt (Tal's Mac run, discharges/2000 mean by profile)"] = {p: round(mean(int(r["discharges"]) / 2000 for r in tal if r["profile"] == p), 3) for p in {r["profile"] for r in tal}}

# ---------- storage (Appendix B) ----------
st = []
for k, s in enumerate((0, 2, 4, 6, 8), start=1):
    d = read_new(RES / "results" / "storage" / f"B{k}.csv")
    assert d["buffer size"] == str(s) and d["audit"] == "ok"
    st.append((s, int(d["number entered"]), round(int(d["number entered"]) / 5000, 4), int(d["number left"]), round(int(d["number left"]) / 5000, 4)))
rep["storage (s, admitted, adm/s, departed, dep/s)"] = st

# ---------- timing ----------
tim = []
for k, (g, b) in enumerate((((20, 60), 4), ((30, 40), 6), ((60, 80), 6), ((40, 120), 8)), start=1):
    d = read_new(RES / "results" / "timing" / f"T{k}.csv")
    T, w, c = int(d["T"]), int(d["warmup"]), int(d["cool down"])
    el = int(d["simulation time"]) / 1000
    tim.append(dict(grid=g, belts=b, allocated=T + w + c, window=c, elapsed=round(el, 1), per_step=round(el / (T + w), 3),
                    per_meas=round(el / T, 3), entered=int(d["number entered"]), adm_rate=round(int(d["number entered"]) / T, 2),
                    flow=round(float(d["mean flow time"]), 1), dep_rate=round(int(d["number left"]) / T, 3),
                    little=round(int(d["number entered"]) / T * float(d["mean flow time"]))))
rep["timing table"] = tim
# batch copy of the same configurations (run under load) for comparison
rep["timing: batch copies of the same runs (elapsed s)"] = [round(new_cfg[(t["grid"], "a", t["belts"], 4, 4)]["simtime"] / 1000, 1) for t in tim]

stp = []
for k, (g, b) in enumerate((((20, 60), 4), ((30, 40), 6), ((40, 120), 8)), start=1):
    ns = [int(l.split(",")[3]) for l in (RES / "logs" / f"P{k}.log").read_text().splitlines() if l.startswith("TIMING")]
    assert len(ns) == 300
    s = sorted(ns)
    nr = lambda q: s[math.ceil(q * len(s)) - 1] / 1e6
    stp.append(dict(grid=g, belts=b, median=round(nr(0.5), 2), p95=round(nr(0.95), 2), p99=round(nr(0.99), 2),
                    over1s=sum(x > 1e9 for x in ns), mean=round(mean(ns) / 1e6, 1), max=round(max(ns) / 1e9, 3)))
rep["step timing (nearest rank)"] = stp

(OUT / "report.json").write_text(json.dumps(rep, indent=1, default=str), encoding="utf-8")
print(json.dumps(rep, indent=1, default=str))

# ---------- warm-up window check and exact speed gains ----------
from statistics import quantiles
wd = [abs(mean(n["blocks"][:40]) - mean(n["blocks"][10:])) / 100 for n in new_cfg.values()]
print("WINDOW new: median %.3f, p95 %.3f, max %.3f" % (median(wd), quantiles(wd, n=100, method="inclusive")[94], max(wd)))
g = (40, 120)
print("SPEED gains exact 8b F4:", round(rate(new_cfg, (g, "a", 8, 4, 2)) - rate(new_cfg, (g, "a", 8, 4, 1)), 3),
      round(rate(new_cfg, (g, "a", 8, 4, 4)) - rate(new_cfg, (g, "a", 8, 4, 3)), 3))
for k in [((34, 34), "b", 8, 2, 1), ((40, 120), "a", 8, 4, 1), ((69, 69), "a", 8, 4, 2), ((80, 60), "b", 8, 4, 2)]:
    print("CELL", k, "old", rate(old_cfg, k), "new", rate(new_cfg, k))
