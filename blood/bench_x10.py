#!/usr/bin/env python3
"""Blood Zerodha x10 benchmark, shaped like the Go harness stats file.

Go reference harness (baselines/zerodha_bench_x10_stats_latest.txt on
base/b4-codehound): 5000 iterations, 80/15/5 retail/active/HFT mix,
48 workers, cache on, compliant mode, 10 runs.

This driver does the same work with the built Blood binary: the tier
iteration totals match the Go mix (4000 retail, 750 active, 250 HFT at
5000 total), split across --workers parallel shard processes. Each shard
runs `corepdf bench <tier> <n> <cache> <mode>` sequentially per tier.

Usage (from blood/):
  python3 bench_x10.py [--runs 10] [--workers 48] [--total 5000]
                       [--mode comply|nocomply] [--cache cache|nocache]
                       [--binary ./corepdf]
"""
import argparse
import concurrent.futures
import os
import resource
import re
import statistics
import subprocess
import sys
import time

TIERS = (("retail", 0.80), ("active", 0.15), ("hft", 0.05))


def shard_counts(total, workers, idx):
    counts = {}
    for tier, share in TIERS:
        tier_total = round(total * share)
        base, rem = divmod(tier_total, workers)
        counts[tier] = base + (1 if idx < rem else 0)
    return counts


def run_shard(binary, counts, cache, mode):
    for tier, n in counts.items():
        if n == 0:
            continue
        p = subprocess.run(
            [binary, "bench", tier, str(n), cache, mode],
            capture_output=True, text=True,
        )
        if p.returncode != 0 or "ops_per_sec=" not in p.stdout:
            raise RuntimeError(f"bench {tier} {n} failed rc={p.returncode}: {p.stdout} {p.stderr}")
    return counts


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--runs", type=int, default=10)
    ap.add_argument("--workers", type=int, default=48)
    ap.add_argument("--total", type=int, default=5000)
    ap.add_argument("--mode", choices=["comply", "nocomply"], default="comply")
    ap.add_argument("--cache", choices=["cache", "nocache"], default="cache")
    ap.add_argument("--binary", default="./corepdf")
    args = ap.parse_args()

    binary = os.path.abspath(args.binary)
    if not os.path.exists(binary):
        env = dict(os.environ)
        env.setdefault("BLOOD_CC", os.path.expanduser("~/.local/opt/llvm-18.1.8/bin/clang"))
        env["PATH"] = os.path.expanduser("~/.blood/bin") + ":" + env["PATH"]
        subprocess.run(["blood", "build", "--release", "-o", binary], check=True, env=env)
    # Bench tier paths resolve relative to cwd (blood/), which is this script's dir.
    os.chdir(os.path.dirname(os.path.abspath(__file__)))

    throughputs = []
    latencies = []
    for run in range(1, args.runs + 1):
        shards = [shard_counts(args.total, args.workers, i) for i in range(args.workers)]
        start = time.monotonic()
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.workers) as ex:
            list(ex.map(lambda c: run_shard(binary, c, args.cache, args.mode), shards))
        wall = time.monotonic() - start
        ops = args.total / wall
        # Little's law: mean latency at W workers saturated = W * 1000 / ops ms.
        latency = args.workers * 1000.0 / ops
        throughputs.append(ops)
        latencies.append(latency)
        print(f"run{run}: {ops:.2f} ops/sec wall={wall:.3f}s avg_latency={latency:.3f}ms")

    peak_rss_mb = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss / 1024.0
    print()
    print("# Blood Zerodha x10 latest summary (bench_x10.py)")
    print()
    print(f"Runs: {args.runs}")
    print(f"Workers: {args.workers}  Total iterations per run: {args.total}  Mode: {args.mode}  Cache: {args.cache}")
    print(f"Best throughput: {max(throughputs):.2f} ops/sec")
    print(f"Worst throughput: {min(throughputs):.2f} ops/sec")
    print(f"Mean throughput: {statistics.mean(throughputs):.2f} ops/sec")
    print(f"Median throughput: {statistics.median(throughputs):.2f} ops/sec")
    print(f"Stddev throughput: {statistics.pstdev(throughputs):.2f} ops/sec")
    print(f"Mean avg latency: {statistics.mean(latencies):.3f} ms")
    print(f"Peak RSS per worker process: {peak_rss_mb:.1f} MB")
    print()
    print("| Run | Throughput | Avg latency |")
    print("|-----|-----------:|------------:|")
    for i, (ops, lat) in enumerate(zip(throughputs, latencies), 1):
        print(f"| run{i} | {ops:.2f} ops/sec | {lat:.3f} ms |")


if __name__ == "__main__":
    main()
