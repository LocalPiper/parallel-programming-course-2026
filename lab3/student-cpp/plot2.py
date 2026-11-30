#!/usr/bin/env python3
"""Stage 2 plots: answered% vs rate, p99 vs rate, pool vs limit."""
import matplotlib.pyplot as plt

# (impl, pool, rate, answered_pct, p99_ms, wrong, orphans, limit, verdict)
DATA = [
    ("blocking", 200, 25,  99.04, 295.5, 0,   0,  0, "HOLDS"),
    ("blocking", 200, 50,  99.01, 295.3, 0,   0,  0, "HOLDS"),
    ("blocking", 200, 75,  91.62, 295.6, 0,   0,  0, "fails"),
    ("blocking", 400, 50,  99.05, 295.3, 1,   0,  0, "fails"),
    ("blocking", 400, 100, 99.07, 295.2, 0,   0,  0, "HOLDS"),
    ("blocking", 400, 125, 99.05, 295.4, 1,   0,  0, "fails"),
    ("coro",     None, 50,  98.15, 297.2, 0,   0,  0, "HOLDS"),
    ("coro",     None, 100, 98.28, 297.2, 0,   0,  0, "HOLDS"),
    ("coro",     None, 200, 98.11, 298.8, 254, 70, 0, "fails"),
]

# ---------- Graph 1: answered% vs rate ----------
fig, ax = plt.subplots(figsize=(9, 5))
series = [
    ("blocking pool=200", lambda d: d[0] == "blocking" and d[1] == 200),
    ("blocking pool=400", lambda d: d[0] == "blocking" and d[1] == 400),
    ("coro",              lambda d: d[0] == "coro"),
]
for label, pred in series:
    pts = [(r, a) for (i, p, r, a, *_rest) in DATA if pred((i, p, r, a, *_rest))]
    xs, ys = zip(*pts)
    ax.plot(xs, ys, "o-", label=label)
ax.axhline(98, color="red", linestyle="--", label="HOLDS threshold (answered = 98%)")
ax.set_xlabel("rate (searches/s)")
ax.set_ylabel("answered%")
ax.set_title("Answered% vs rate: where each version stops holding")
ax.grid(True, alpha=0.3)
ax.legend()
plt.tight_layout()
plt.savefig("out/graph1_answered.png", dpi=120)
print("out/graph1_answered.png")

# ---------- Graph 2: p99 vs rate ----------
fig, ax = plt.subplots(figsize=(9, 5))
for label, pred in series:
    pts = [(r, p99) for (i, p, r, a, p99, *_rest) in DATA if pred((i, p, r, a, p99, *_rest))]
    xs, ys = zip(*pts)
    ax.plot(xs, ys, "o-", label=label)
ax.axhline(300, color="red", linestyle="--", label="deadline (300 ms)")
ax.set_xlabel("rate (searches/s)")
ax.set_ylabel("p99, ms")
ax.set_title("p99 vs rate: always ~295 ms (watchdog), fails by answered%, not p99")
ax.set_ylim(290, 305)
ax.grid(True, alpha=0.3)
ax.legend()
plt.tight_layout()
plt.savefig("out/graph2_p99.png", dpi=120)
print("out/graph2_p99.png")

# ---------- Graph 3: pool size vs max HOLDS rate ----------
fig, ax = plt.subplots(figsize=(7, 5))
pools  = [200, 400]
limits = [50, 100]   # last HOLDS rate for each pool
ax.plot(pools, limits, "o-", color="tab:blue")
for x, y in zip(pools, limits):
    ax.annotate(f"{y} rps", (x, y), textcoords="offset points", xytext=(0, 10), ha="center")
ax.set_xlabel("blocking pool size")
ax.set_ylabel("max HOLDS rate (searches/s)")
ax.set_title("Blocking: pool 200 -> 400 doubles the throughput limit (Little's law)")
ax.set_xticks(pools)
ax.grid(True, alpha=0.3)
plt.tight_layout()
plt.savefig("out/graph3_pool.png", dpi=120)
print("out/graph3_pool.png")

print("done: 3 PNGs in out/")