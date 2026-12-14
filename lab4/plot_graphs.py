"""Строит два графика из benchmark_results.json."""
import json
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

ROOT = Path(__file__).resolve().parent
DATA = ROOT / "benchmark_results.json"
GRAPHS = ROOT / "graphs"
GRAPHS.mkdir(exist_ok=True)

data = json.loads(DATA.read_text())

# --- График 1: масштабируемость ---
fig, ax = plt.subplots(figsize=(8, 5))
for level in (1, 2):
    xs, ys = [], []
    for p in (1, 2, 4, 8):
        r = data.get(f"L{level}_P{p}")
        if r and r.get("avg_time_s") is not None:
            xs.append(p)
            ys.append(r["avg_time_s"] * 1000.0)  # мс
    ax.plot(xs, ys, marker="o", label=f"Level {level}")
ax.set_xlabel("Число партиций P")
ax.set_ylabel("Среднее время, мс")
ax.set_title("Масштабируемость: время от числа партиций")
ax.set_xticks([1, 2, 4, 8])
ax.grid(True)
ax.legend()
fig.tight_layout()
fig.savefig(GRAPHS / "graph1_scalability.png", dpi=150)
plt.close(fig)

# --- График 2: сетевой трафик ---
levels = [1, 2, 4]
labels, shuffles = [], []
for level in levels:
    r = data.get(f"L{level}_P4")
    if r is None:
        for p in (1, 2, 4, 8):
            if data.get(f"L{level}_P{p}"):
                r = data[f"L{level}_P{p}"]
                break
    labels.append(f"Level {level}")
    shuffles.append(r["shuffle"] if r else 0)

fig, ax = plt.subplots(figsize=(8, 5))
bars = ax.bar(labels, shuffles, color=["#4c72b0", "#55a868", "#c44e52"])
ax.set_ylabel("Записей в shuffle-журнале")
ax.set_title("Сетевой трафик: размер shuffle-журнала")
for bar, val in zip(bars, shuffles):
    ax.text(bar.get_x() + bar.get_width() / 2, val,
            f"{val:,}".replace(",", " "), ha="center", va="bottom")
ax.grid(True, axis="y")
fig.tight_layout()
fig.savefig(GRAPHS / "graph2_shuffle.png", dpi=150)
plt.close(fig)

print("Графики сохранены в", GRAPHS)