"""Build the R1 job list (jobs.tsv) and copy the layout files it needs into layouts/.

The run parameters are taken from the archived 2025 results, so every configuration
reported in the paper is rerun with the same layout, horizon, warm-up, funnel and belt settings:
  factorial  - Tables 2-3 and the throughput figures (archive/results_2025.csv, 530 runs)
  demand     - Table 4, fast belts, 40x120 grid, 11 profiles, 20,000 steps
  slowbelt   - slow-belt demand study, 34x34 grid, 3 profiles x seeds 1-6, 2,000 steps
  storage    - Appendix B, 60x80 grid, 15 belts, storage 0/2/4/6/8 (from an earlier 2024 results file)
  timing     - Table 5 runs and per-step timing; run serially on an idle machine after the batch

Usage: python make_jobs.py [path to the original Sorting archive]
Without an argument the job lists are rebuilt from archive/results_2025.csv and the layouts already in
layouts/ are kept. With the original archive folder, the layout files are also copied again from it.
"""

import csv
import os
import shutil
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ARCHIVE = Path(sys.argv[1]) if len(sys.argv) > 1 else None
LAYOUT_ROOT = ARCHIVE / "Experiment_April2024_Funnels" / "Funnel Layout Files" if ARCHIVE else None


def find_layout(name):
    hits = [p for p in LAYOUT_ROOT.rglob(name)
            if "OLD" not in p.parts and "more runs old" not in p.parts]
    contents = {p.read_bytes() for p in hits}
    if len(contents) != 1:
        raise ValueError(f"{name}: {len(hits)} candidates, {len(contents)} distinct contents")
    return hits[0]


def command(layout, T, warmup, buffer, exit_rate, seed, dist, out, extra=""):
    return (f"./sim -d layouts/{layout} -T {T} -w {warmup} -c {warmup} -bl 100 -f "
            f"-b {buffer} -e {exit_rate} -s {seed} -dis {dist} --audit -H -r {out}{extra}")


jobs = []  # (job id, group, estimated seconds, command)

with open(HERE / "archive" / "results_2025.csv", newline="", encoding="utf-8-sig") as f:
    rows = [r for r in csv.reader(f) if r and r[0].strip() and not r[0].startswith("file")]
factorial = [r for r in rows if not (len(r) > 24 and r[24].strip()[:1].isalpha())]
for k, r in enumerate(factorial, start=1):
    name, T, seed, warmup, buffer, rate = r[0], r[3], r[4], r[5], r[7], r[8]
    jid = f"F{k:03d}"
    jobs.append((jid, "factorial", float(r[21]) / 1000,
                 command(name, T, warmup, buffer, rate, seed, "uniform", f"results/factorial/{jid}.csv")))

demand_profiles = ["uniform"] + [f"discrete{g}" for g in (5, 10, 15, 20, 25)] + [f"discrete{g}rev" for g in (5, 10, 15, 20, 25)]
for k, prof in enumerate(demand_profiles, start=1):
    jid = f"D{k:02d}"
    jobs.append((jid, "demand", 9600,
                 command("42X122_In40S_F8_Z4.txt", 20000, 984, 0, 4, 0, prof, f"results/demand/{jid}.csv")))

k = 0
for seed in range(1, 7):
    for prof in ("uniform", "discrete25", "discrete25rev"):
        k += 1
        jid = f"S{k:02d}"
        jobs.append((jid, "slowbelt", 120,
                     command("36X36_In20S_F8_Z4.txt", 2000, 432, 0, 1, seed, prof, f"results/slowbelt/{jid}.csv")))

for k, storage in enumerate((0, 2, 4, 6, 8), start=1):
    jid = f"B{k}"
    jobs.append((jid, "storage", 2000,
                 command("62X82_In40S_F15_Z4.txt", 5000, 576, storage, 2, 0, "uniform", f"results/storage/{jid}.csv")))

timing = []
for k, (name, warmup) in enumerate((("22X62_In20S_F4_Z4.txt", 504), ("32X42_In20S_F6_Z4.txt", 444),
                                    ("62X82_In40S_F6_Z4.txt", 864), ("42X122_In40S_F8_Z4.txt", 984)), start=1):
    jid = f"T{k}"
    timing.append((jid, "timing", 0, command(name, 5000, warmup, 0, 4, 0, "uniform", f"results/timing/{jid}.csv")))
for k, (name, warmup) in enumerate((("22X62_In20S_F4_Z4.txt", 504), ("32X42_In20S_F6_Z4.txt", 444),
                                    ("42X122_In40S_F8_Z4.txt", 984)), start=1):
    jid = f"P{k}"
    timing.append((jid, "steptiming", 0,
                   command(name, 5000, warmup, 0, 4, 0, "uniform", f"results/steptiming/{jid}.csv",
                           extra=" --step_timing 300")))

# longest first, so the 20,000-step runs do not finish last
jobs.sort(key=lambda j: -j[2])

layouts = HERE / "layouts"
layouts.mkdir(exist_ok=True)
names = {cmd.split("layouts/")[1].split()[0] for _, _, _, cmd in jobs + timing}
for name in sorted(names):
    if LAYOUT_ROOT:
        shutil.copy2(find_layout(name), layouts / name)
    elif not (layouts / name).exists():
        raise FileNotFoundError(f"layouts/{name} is missing; pass the original archive folder")

with open(HERE / "jobs.tsv", "w", newline="\n") as f:
    for jid, group, est, cmd in jobs:
        f.write(f"{jid}\t{group}\t{cmd}\n")
with open(HERE / "timing_jobs.tsv", "w", newline="\n") as f:
    for jid, group, est, cmd in timing:
        f.write(f"{jid}\t{group}\t{cmd}\n")

total = sum(j[2] for j in jobs)
print(f"{len(jobs)} batch jobs ({total / 3600:.1f} CPU hours estimated), {len(timing)} timing jobs, {len(names)} layouts")
