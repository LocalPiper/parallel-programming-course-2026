#!/usr/bin/env python3
import json, matplotlib.pyplot as plt

with open("out/bench.json") as f:
    r = json.load(f)

WANT = ["Q1", "Q2", "Q6", "Q11"]
IMPLS = ["static", "dynamic"]

# --- Graph 1: speedup vs threads, one subplot per query ---
fig, axes = plt.subplots(2, 2, figsize=(12, 9))
for ax, q in zip(axes.flat, WANT):
    base = r["speedup"]["seq_1"][q]
    xs = [1, 2, 4, 8, 16]
    ax.plot(xs, xs, "k--", label="ideal (y=x)", alpha=0.5)
    for impl in IMPLS:
        ys = [base / r["speedup"][f"{impl}_{t}"][q] for t in xs]
        ax.plot(xs, ys, "o-", label=impl)
    ax.set_title(f"{q}  (seq base = {base:.0f} ms)")
    ax.set_xlabel("threads"); ax.set_ylabel("speedup vs seq(1)")
    ax.set_xticks(xs); ax.grid(True, alpha=0.3); ax.legend()
plt.tight_layout(); plt.savefig("out/graph1_speedup.png", dpi=120)
print("out/graph1_speedup.png")

# --- Graph 2: time vs chunk (dynamic, threads=8) on Q1 and Q6 ---
fig, ax = plt.subplots(figsize=(8, 5))
chunks = sorted(map(int, r["chunk"].keys()))
for q in ("Q1", "Q6"):
    ys = [r["chunk"][str(c)][q] for c in chunks]
    ax.plot(chunks, ys, "o-", label=q)
ax.set_xscale("log"); ax.set_xlabel("chunk size (log)"); ax.set_ylabel("time, ms")
ax.set_title("dynamic, threads=8: time vs chunk size")
ax.grid(True, alpha=0.3, which="both"); ax.legend()
plt.tight_layout(); plt.savefig("out/graph2_chunk.png", dpi=120)
print("out/graph2_chunk.png")

# --- Graph 3: per-thread work (Q1, threads=8) ---
fig, axes = plt.subplots(1, 2, figsize=(12, 4))
for ax, impl in zip(axes, IMPLS):
    nums = r["per_thread"].get(impl, [])
    ax.bar(range(len(nums)), nums)
    ax.set_title(f"{impl}, Q1, threads=8: first flights per thread")
    ax.set_xlabel("thread"); ax.set_ylabel("first_processed")
    ax.grid(True, alpha=0.3, axis="y")
plt.tight_layout(); plt.savefig("out/graph3_per_thread.png", dpi=120)
print("out/graph3_per_thread.png")