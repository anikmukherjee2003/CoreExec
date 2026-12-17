"""Render CoreExec CSV measurements as standalone SVG bar charts."""
import argparse
import csv
from html import escape
from pathlib import Path


def chart(destination, title, unit, entries):
    if not entries:
        return
    peak = max(value for _, value, _ in entries) or 1
    height = 84 + 29 * len(entries)
    svg = [
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 840 {height}" '
        f'role="img" aria-label="{escape(title)}">',
        '<rect width="100%" height="100%" fill="#f7fafc"/>',
        '<g font-family="sans-serif" font-size="13" fill="#19334b">',
        f'<text x="22" y="33" font-size="19" font-weight="bold">{escape(title)}</text>',
        f'<text x="810" y="33" text-anchor="end">{escape(unit)}</text>',
    ]
    for index, (label, value, accent) in enumerate(entries):
        y = 55 + index * 29
        width = value * 385 / peak
        color = "#007c79" if accent else "#526da1"
        svg.extend([
            f'<text x="22" y="{y + 14}">{escape(label)}</text>',
            f'<rect x="345" y="{y}" width="{width:.3f}" height="18" fill="{color}"/>',
            f'<text x="{353 + width:.2f}" y="{y + 14}">{value:.4g}</text>',
        ])
    svg.append("</g></svg>")
    destination.write_text("\n".join(svg) + "\n", encoding="utf-8")


def workers(row):
    return "1 worker" if row["threads"] == "1" else row["threads"] + " workers"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=Path)
    parser.add_argument("--out", type=Path)
    args = parser.parse_args()
    out = args.out or args.csv.parent
    out.mkdir(parents=True, exist_ok=True)
    with args.csv.open(newline="", encoding="utf-8") as source:
        rows = list(csv.DictReader(source))
    if not rows:
        parser.error("no measurements")
    for field, title, unit in [
        ("median_ms", "Serial and parallel execution", "ms"),
        ("speedup", "Speedup by worker count", "× serial rate"),
        ("efficiency", "Parallel efficiency", "%"),
    ]:
        entries = []
        for row in rows:
            if row["variant"] not in ("serial", "parallel"):
                continue
            parallel = row["variant"] == "parallel"
            if field != "median_ms" and not parallel:
                continue
            kind = workers(row) if parallel else "serial"
            label = f'{row["study"]} · {size(row)} · {kind}'
            scale = 100 if field == "efficiency" else 1
            entries.append((label, float(row[field]) * scale, parallel))
        chart(out / (field + ".svg"), title, unit, entries)
    tiles, counters = [], []
    for row in rows:
        variant = row["variant"]
        time = float(row["median_ms"])
        if variant in ("blocked", "parallel_blocked"):
            parallel = variant == "parallel_blocked"
            kind = workers(row) if parallel else "serial"
            label = f'{size(row)} · tile {row["tile"]} · {kind}'
            tiles.append((label, time, parallel))
        if row["study"] == "false-sharing":
            label = f'{row["size"]} each · {workers(row)} · {variant}'
            counters.append((label, time, variant == "separated"))
    chart(out / "tiles.svg", "Matrix blocking", "ms", tiles)
    chart(out / "sharing.svg", "Atomic counter placement", "ms", counters)


def size(row):
    if row["study"] == "matrix":
        return "×".join(row[key] for key in ("rows", "inner", "cols"))
    return row["size"]


if __name__ == "__main__":
    main()
