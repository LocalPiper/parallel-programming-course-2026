#!/usr/bin/env python3
"""Runs stage1 for Q1,Q2,Q6,Q11 across impls/threads, takes median of 5 runs."""
import subprocess, statistics, re, sys, os, json

BIN = "out/stage1"
ARGS = ["--schedule", "../data/schedule.bin", "--queries", "../data/queries.txt"]
RUNS = 5
WANT = ["Q1", "Q2", "Q6", "Q11"]

def run_once(impl, threads, chunk=None, verbose=False):
    cmd = [BIN] + ARGS + ["--impl", impl, "--threads", str(threads)]
    if chunk is not None:
        cmd += ["--chunk", str(chunk)]
    env = os.environ.copy()
    if verbose: env["STAGE1_VERBOSE"] = "1"
    out = subprocess.run(cmd, capture_output=True, text=True, env=env)
    times, verbose_lines = {}, []
    for line in out.stdout.splitlines():
        m = re.match(r"(Q\d+) .* ms=(\d+)", line)
        if m and m.group(1) in WANT:
            times[m.group(1)] = int(m.group(2))
    for line in out.stderr.splitlines():
        if "per-thread" in line:
            verbose_lines.append(line)
    return times, verbose_lines

def median_times(impl, threads, chunk=None):
    all_times = {q: [] for q in WANT}
    verbose_last = []
    for i in range(RUNS):
        t, v = run_once(impl, threads, chunk, verbose=(i == RUNS-1))
        for q, ms in t.items(): all_times[q].append(ms)
        if v: verbose_last = v
    return {q: statistics.median(v) for q, v in all_times.items()}, verbose_last

if __name__ == "__main__":
    result = {"speedup": {}, "chunk": {}, "per_thread": {}}

    # (a) speedup: seq + static + dynamic at threads=1,2,4,8,16
    configs = [("seq", 1, None)] + [(impl, t, None) for impl in ("static", "dynamic")
                                    for t in (1, 2, 4, 8, 16)]
    for impl, t, _ in configs:
        med, _ = median_times(impl, t)
        result["speedup"][f"{impl}_{t}"] = med
        print(f"{impl:8s} t={t:2d}  " + "  ".join(f"{q}={med[q]:6.0f}" for q in WANT))

    # (b) chunk sweep for dynamic at threads=8
    for chunk in (1, 4, 16, 64, 256, 1024):
        med, _ = median_times("dynamic", 8, chunk=chunk)
        result["chunk"][str(chunk)] = med
        print(f"dynamic  chunk={chunk:4d}  " + "  ".join(f"{q}={med[q]:6.0f}" for q in WANT))

    # (c) per-thread work on Q1 for static and dynamic at threads=8
    for impl in ("static", "dynamic"):
        _, v = median_times(impl, 8, chunk=(16 if impl == "dynamic" else None))
        if v:
            nums = list(map(int, v[0].split("]")[1].split()))
            result["per_thread"][impl] = nums
            print(f"per-thread {impl}: {nums}")

    with open("out/bench.json", "w") as f:
        json.dump(result, f, indent=2)
    print("\nsaved out/bench.json")