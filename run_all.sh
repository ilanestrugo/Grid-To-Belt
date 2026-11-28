#!/usr/bin/env bash
# Rerun every experiment of the R1 manuscript.
# Usage: ./run_all.sh [parallel jobs, default 16]
# 1. builds ./sim from main.cpp and records the build in results/manifest.txt
# 2. runs jobs.tsv in parallel (longest first); finished jobs are skipped on restart
# 3. runs timing_jobs.tsv one at a time, so the reported times come from an otherwise idle machine
set -u
cd "$(dirname "$0")"
P=${1:-16}
mkdir -p logs results/{factorial,demand,slowbelt,storage,timing,steptiming}

g++ -O3 -std=c++17 -o sim main.cpp || exit 1
{
  echo "started   $(date -Is)"
  echo "host      $(hostname)"
  echo "cpu       $(lscpu | sed -n 's/^Model name: *//p')"
  echo "compiler  $(g++ --version | head -1)"
  echo "flags     -O3 -std=c++17"
  echo "main.cpp  $(sha256sum main.cpp | cut -d' ' -f1)"
  echo "jobs.tsv  $(sha256sum jobs.tsv | cut -d' ' -f1)"
} > results/manifest.txt

cut -f1,3 jobs.tsv | xargs -P "$P" -d '\n' -n 1 ./run_job.sh

echo "batch done $(date -Is)" >> results/manifest.txt
cut -f1,3 timing_jobs.tsv | xargs -P 1 -d '\n' -n 1 ./run_job.sh
echo "timing done $(date -Is)" >> results/manifest.txt
touch results/ALL_DONE
