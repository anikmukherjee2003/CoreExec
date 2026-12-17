"""Validate a paired CoreExec CSV and plot scheduler and timing cost ratios."""
import argparse
import csv
from html import escape
from math import isclose, isfinite, log2
from pathlib import Path


def load(path):
    groups = {}
    baselines = {}
    settings = None
    variants = {(kind, mode) for kind in ("fifo", "stealing") for mode in (0, 1)}
    with path.open(encoding="utf-8", newline="") as stream:
        for row in csv.DictReader(stream):
            key = tuple(row[k] for k in ("workload", "size", "grain", "tile"))
            workers = int(row["threads"])
            group = groups.setdefault((key, workers), {})
            variant = row["scheduler"], int(row["timing"])
            counts = list(map(int, row["per_worker"].split()))
            repeat, warmup = int(row["repeat"]), int(row["warmup"])
            trials = repeat + warmup
            metadata = (row["environment"], repeat, warmup)
            if settings is None:
                settings = metadata
            size, grain = map(int, key[1:3])
            if (metadata != settings or not row["environment"] or repeat <= 0 or warmup < 0
                    or min(size, grain, workers) <= 0 or variant not in variants):
                raise ValueError(f"Inconsistent configuration for {key}, {workers}, {variant}")
            tasks = size + (key[0] == "irregular")
            if key[0] in ("matrix", "reduction"):
                tasks = (size + grain - 1) // grain
            ms = float(row["median_ms"])
            serial = float(row["serial_ms"])
            steals, failed = int(row["steals"]), int(row["failed_steals"])
            if (variant in group or len(counts) != workers or min(counts) < 0
                    or sum(counts) != tasks * trials or not 1 <= int(row["peak_queued"]) <= tasks
                    or not isfinite(ms) or ms <= 0 or not isfinite(serial) or serial <= 0
                    or baselines.setdefault(key, serial) != serial
                    or not 0 <= float(row["mad_ms"]) <= ms
                    or not isclose(float(row["tasks_s"]), tasks * 1000 / ms, rel_tol=1e-7)
                    or not isclose(float(row["speedup"]), serial / ms, rel_tol=1e-7)
                    or not isclose(float(row["efficiency"]), serial / ms / workers, rel_tol=1e-7)
                    or not 0 <= steals <= sum(counts) or failed < 0
                    or ((variant[0] == "fifo" or workers == 1) and (steals or failed))
                    or (variant[1] and not 0 <= float(row["utilization"]) <= 1)
                    or (variant[1] and not 0 <= float(row["latency_ns"]) < float("inf"))
                    or (not variant[1] and (row["latency_ns"] or row["utilization"]))):
                raise ValueError(f"Invalid measurements for {key}, {workers}, {variant}")
            group[variant] = ms
    if not groups:
        raise ValueError("No measurements")
    workers = {count for _, count in groups}
    for case in baselines:
        for count in workers:
            if set(groups.get((case, count), {})) != variants:
                raise ValueError(f"Incomplete comparison for {case}, {count} workers")
    return groups


def render(groups, destination, title, subtitle, numerator, denominator):
    cases = list(dict.fromkeys(key for key, _ in groups))
    workers = sorted({w for _, w in groups})
    width = max(790, 325 + len(workers) * 108)
    height = 118 + 34 * len(cases)
    svg = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {width} {height}">',
           f'<title>{escape(title)}</title>',
           '<rect width="100%" height="100%" fill="#f6f9fc"/>',
           '<g font-family="sans-serif" font-size="14" fill="#19334b">',
           f'<text x="20" y="30" font-size="20" font-weight="bold">{escape(title)}</text>',
           f'<text x="20" y="55">{escape(subtitle)}</text>',
           '<text x="20" y="88">Workload · size · grain · tile</text>']
    for j, count in enumerate(workers):
        svg.append(f'<text x="{355+j*108}" y="88" text-anchor="middle">{count} thread'
                   f'{"s" if count > 1 else ""}</text>')
    for i, case in enumerate(cases):
        y = 100 + 34 * i
        label = " · ".join(case)
        svg.append(f'<text x="20" y="{y+19}">{escape(label)}</text>')
        for j, count in enumerate(workers):
            data = groups[case, count]
            ratio = data[numerator] / data[denominator]
            color = "#008978" if ratio > 1 else "#c46a2c"
            alpha = min(.55, abs(log2(ratio)) + .04)
            x = 305 + j * 108
            svg.append(f'<rect x="{x}" y="{y}" width="100" height="29" rx="4" '
                       f'fill="{color}" opacity="{alpha:.3f}"/>')
            svg.append(f'<text x="{x+50}" y="{y+19}" text-anchor="middle">{ratio:.3f}×</text>')
    svg.append("</g></svg>")
    destination.write_text("\n".join(svg) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=Path)
    parser.add_argument("--out", type=Path)
    args = parser.parse_args()
    groups = load(args.csv)
    out = args.out or args.csv.parent
    out.mkdir(parents=True, exist_ok=True)
    render(groups, out / "schedulers.svg", "FIFO time / work-stealing time",
           "Timing off. Above 1 favors stealing. Below 1 favors FIFO.",
           ("fifo", 0), ("stealing", 0))
    for kind in ("fifo", "stealing"):
        render(groups, out / f"timing-{kind}.svg", f"Timing off / timing on · {kind}",
               "Below 1 indicates slower execution with timing enabled. Small differences may be noise.",
               (kind, 0), (kind, 1))


if __name__ == "__main__":
    main()
