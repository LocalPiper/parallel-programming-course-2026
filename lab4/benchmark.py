"""Прогон стенда для отчёта ЛР4: Level 1/2 × P∈{1,2,4,8} × 3 запуска + Level 4 (P=4)."""
import json
import re
import subprocess
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent
RUN_SH = ROOT / "student-cpp" / "run.sh"
OUT = ROOT / "benchmark_results.json"


def run_once(level: int, partitions: int, map_workers: int = 4, timeout: int = 300):
    cmd = [
        "bash", str(RUN_SH),
        "--level", str(level),
        "--partitions", str(partitions),
        "--map-workers", str(map_workers),
        "--timeout", str(timeout),
    ]
    t0 = time.perf_counter()
    proc = subprocess.run(cmd, capture_output=True, text=True)
    elapsed = time.perf_counter() - t0
    if proc.returncode != 0:
        raise RuntimeError(
            f"level={level} P={partitions} failed (rc={proc.returncode})\n"
            f"CMD: {' '.join(cmd)}\n"
            f"STDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}"
        )
    m = re.search(r"shuffle=(\d+)", proc.stdout)
    shuffle = int(m.group(1)) if m else None
    m2 = re.search(r"повторных выдач=(\d+)", proc.stdout)
    redel = int(m2.group(1)) if m2 else None
    return elapsed, shuffle, redel


def main():
    configs = []
    for level in (1, 2):
        for p in (1, 2, 4, 8):
            for run in range(3):
                configs.append((level, p, run))
    configs.append((4, 4, 0))  # Level 4 только для графика трафика

    results = {}
    for level, p, run in configs:
        key = f"L{level}_P{p}"
        results.setdefault(key, {
            "level": level,
            "partitions": p,
            "times_s": [],
            "shuffle": None,
            "redeliveries": None,
        })
        print(f"Running level={level} P={p} run={run+1} ...", flush=True)
        elapsed, shuffle, redel = run_once(level, p)
        results[key]["times_s"].append(elapsed)
        results[key]["shuffle"] = shuffle
        results[key]["redeliveries"] = redel
        print(f"  time={elapsed:.3f}s  shuffle={shuffle}  redeliveries={redel}", flush=True)

    for r in results.values():
        r["avg_time_s"] = sum(r["times_s"]) / len(r["times_s"])

    OUT.write_text(json.dumps(results, indent=2))
    print(f"\nСохранено: {OUT}")
    print(json.dumps(results, indent=2))


if __name__ == "__main__":
    main()