# Grid-To-Belt

Simulation code and data for the paper

> Ilan Estrugo, Tal Raviv and Yossi Bukchin, *A Grid-to-Belt Sortation Architecture for High-Throughput Sorting*, revised manuscript under review at the Flexible Services and Manufacturing Journal (FLEX-D-26-00473).

A grid of four-way conveyors presorts parcels to several sortation belts. Each belt receives parcels from a group of grid output cells through a funnel. The simulator routes every parcel on a time-expanded graph that reserves its grid moves, its place in the funnel and its discharge slot on the belt. It reports the throughput under saturated input.

This repository holds the single simulator version (label `g2b-r1`) behind every simulated number in the revised manuscript, the inputs of every run, the raw outputs of the full rerun, and the script that recomputes the reported tables.

## Contents

| Path | What it is |
|---|---|
| `main.cpp` | The simulator (C++17, single file). |
| `argparse.hpp` | Command-line parser by Pranav Srinivas Kumar ([p-ranav/argparse](https://github.com/p-ranav/argparse)), MIT licence. |
| `layouts/` | The 217 grid layout files used in the experiments. |
| `jobs.tsv`, `timing_jobs.tsv` | One line per run: job id, experiment group, command line (564 batch runs and 7 timing runs). |
| `make_jobs.py` | Builds the two job lists from the run parameters of the submitted version. |
| `run_all.sh`, `run_job.sh` | Compile the simulator and run every job (batch in parallel, then the timing runs one at a time). |
| `rerun_shlomo6/` | Raw outputs (`results/`), logs (`logs/`) and build record (`results/manifest.txt`) of the full rerun. |
| `analyze_rerun.py` | Recomputes the reported tables and numbers from `rerun_shlomo6/` into `rerun_shlomo6/analysis/`. |
| `archive/results_2025.csv` | Results of the submitted version (2025 builds), for comparison. |

## Build and run

```bash
g++ -O3 -std=c++17 -o sim main.cpp
./sim -d layouts/22X62_In20S_F4_Z4.txt -T 5000 -w 504 -c 504 -bl 100 -f -b 0 -e 4 -s 0 -dis uniform --audit -H -r out.csv
```

The rerun used g++ 13.3.0 on Ubuntu 24.04 (AMD Ryzen 9 5950X). Visual C++ 2022 (`cl /O2 /EHsc /std:c++17 /permissive- main.cpp`) gives identical output.

Main options:

| Option | Meaning |
|---|---|
| `-d FILE` | Layout file. |
| `-T N` | Measured steps (a multiple of the block length). |
| `-w N`, `-c N` | Warm-up steps and terminal clearance steps; the experiments use 6(W+D) for a W x D layout array. |
| `-bl N` | Block length for the per-block departure counts (100). |
| `-f` | Grid with funnels. |
| `-b N` | Residual storage per funnel (parcels kept after discharge). |
| `-e N` | Discharge slots per step on each belt (1, 2, 3, 4 for belt speeds 0.5, 1.0, 1.5, 2.0 m/s). |
| `-s N` | Random seed. |
| `-dis NAME` | Destination profile: `uniform`, `discreteG`, `discreteGrev` (G = 5, 10, 15, 20, 25; eight belts). |
| `--weights a,b,...` | Integer weight per destination (overrides `-dis`). |
| `--audit` | Checks, for each belt, that the departures counted in the window equal the discharge capacity used in the graph. |
| `--step_timing N` | Times the first N steps after warm-up individually, prints `TIMING,step,admissions,ns` lines and stops. |
| `-H`, `-r FILE` | Write a header line; append the result row to FILE. |

A layout file has three lines: the layout array size `W,D` (including a one-cell border), the input cells `(x,y),...`, and the output cells with their belt `(x,y,belt),...`. File names read `{W}X{D}_In{inputs}{S|SN}_F{belts}_Z{funnel width}.txt`, where `S` places inputs on one edge and outputs on the opposite edge (layout (a)) and `SN` splits them across two pairs of edges (layout (b)).

Each result row gives the run settings, the numbers of parcels admitted and departed in the measured window, their rates per step, movement and flow-time statistics, the audit result (`ok`, `FAIL` or `off`), the version label, and the departures in each block.

## Reproducing the paper

```bash
./run_all.sh 16          # 16 parallel jobs; about 190 CPU hours, 12 hours on 16 cores
python analyze_rerun.py  # Python 3.10 or later
```

`run_all.sh` writes `results/` and `logs/`, records the host, compiler and file hashes in `results/manifest.txt`, and skips jobs that already finished. To recompute the tables from the included rerun without running the simulator, run `analyze_rerun.py` alone: it reads `rerun_shlomo6/`.

## Notes on the destination sampler

`std::uniform_int_distribution` and `std::discrete_distribution` are implemented differently by each standard library, so the same seed gives different destinations with different compilers. This version draws destinations from the raw 32-bit output of `std::mt19937`, which the C++ standard fully specifies, so results are identical on every compiler. For uniform demand the draws coincide with those of the Visual C++ build used for the submitted version, which is why the admissions in `archive/results_2025.csv` are reproduced exactly. All demand profiles consume the same draws, so runs with the same seed share common random numbers.
