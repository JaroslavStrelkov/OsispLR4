import sys
import csv
import statistics
from pathlib import Path
import matplotlib.pyplot as plt

source = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("results/results.csv")
out = source.parent

if not source.exists():
    raise SystemExit(
        f"Файл {source} не найден. Сначала выполните benchmark."
    )

rows = []
with source.open("r", encoding="utf-8-sig", newline="") as f:
    for row in csv.DictReader(f):
        if row.get("count") and row.get("duration_ms"):
            count = int(row["count"])
            deleted = int(row["deleted"])
            duration = float(row["duration_ms"])
            rows.append({
                "count": count,
                "repeat": int(row["repeat"]),
                "deleted": deleted,
                "duration_ms": duration,
                "scenario": row.get("scenario", "full")
            })

if not rows:
    raise SystemExit("В CSV нет измерений.")

counts = sorted({r["count"] for r in rows})
mean_times = []
mean_speeds = []
std_times = []
mean_deleted = []

print("\nПроверка результатов удаления:")
for n in counts:
    subset = [r for r in rows if r["count"] == n]
    times = [r["duration_ms"] for r in subset]
    deleted_values = [r["deleted"] for r in subset]

    avg_time = statistics.mean(times)
    avg_deleted = statistics.mean(deleted_values)
    speeds = [
        r["deleted"] / (r["duration_ms"] / 1000)
        if r["duration_ms"] > 0 else 0
        for r in subset
    ]
    avg_speed = statistics.mean(speeds)

    mean_times.append(avg_time)
    mean_speeds.append(avg_speed)
    mean_deleted.append(avg_deleted)
    std_times.append(
        statistics.stdev(times) if len(times) > 1 else 0
    )

    for r in subset:
        if r["deleted"] != r["count"]:
            print(
                f"ОШИБКА: планировалось {r['count']}, "
                f"удалено {r['deleted']} "
                f"(запуск {r['repeat']})"
            )
    if all(r["deleted"] == r["count"] for r in subset):
        print(f"{n} объектов: все удаления выполнены успешно.")

# Сводная таблица
summary = out / "summary.csv"
with summary.open("w", encoding="utf-8-sig", newline="") as f:
    writer = csv.writer(f)
    writer.writerow([
        "Количество объектов",
        "Количество запусков",
        "Среднее время, мс",
        "Средняя скорость, объектов/с",
        "Среднее количество удалённых объектов"
    ])
    for n, t, speed, deleted in zip(
        counts, mean_times, mean_speeds, mean_deleted
    ):
        writer.writerow([
            n,
            sum(1 for r in rows if r["count"] == n),
            f"{t:.6f}",
            f"{speed:.2f}",
            f"{deleted:.2f}"
        ])

# График 1: время удаления
plt.figure(figsize=(8, 5))
plt.plot(counts, mean_times, marker="o", linewidth=2)
plt.title("Зависимость времени удаления от количества значений")
plt.xlabel("Количество значений, шт.")
plt.ylabel("Среднее время удаления, мс")
plt.grid(True, alpha=0.3)
plt.tight_layout()
plt.savefig(out / "graph_1_time.png", dpi=180)
plt.close()

# График 2: скорость удаления
plt.figure(figsize=(8, 5))
plt.plot(counts, mean_speeds, marker="o", linewidth=2)
plt.title("Скорость пакетного удаления значений")
plt.xlabel("Количество значений, шт.")
plt.ylabel("Скорость удаления, объектов/с")
plt.grid(True, alpha=0.3)
plt.tight_layout()
plt.savefig(out / "graph_2_speed.png", dpi=180)
plt.close()

print("\nГрафики и таблица сохранены:")
print(out / "graph_1_time.png")
print(out / "graph_2_speed.png")
print(summary)