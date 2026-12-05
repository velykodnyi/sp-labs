import csv, sys
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

series = {}
for lock, threads, ops in csv.reader(open(sys.argv[1])):
    series.setdefault(lock, []).append((int(threads), float(ops)))
names = {"global": "один м'ютекс", "striped": "64 м'ютекси"}
for lock, pts in series.items():
    plt.plot([t for t, _ in pts], [o / pts[0][1] for _, o in pts], "o-", label=names[lock])
plt.plot([1, 16], [1, 16], "k:", label="ідеальне")
plt.xscale("log", base=2)
plt.xticks([1, 2, 4, 8, 16], ["1", "2", "4", "8", "16"])
plt.xlabel("потоки")
plt.ylabel("прискорення")
plt.legend()
plt.grid(alpha=0.3)
plt.savefig(sys.argv[2], dpi=150, bbox_inches="tight")
