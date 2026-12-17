"""Ensure a comparison cannot silently pair invalid or mismatched trials."""
import csv
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from compare import load


def main(path):
    load(path)
    with path.open(newline="", encoding="utf-8") as source:
        rows = list(csv.DictReader(source))
    timed = next(i for i, row in enumerate(rows) if row["timing"] == "1")
    with TemporaryDirectory() as folder:
        broken = Path(folder) / "broken.csv"

        def reject(data, case):
            with broken.open("w", newline="", encoding="utf-8") as stream:
                writer = csv.DictWriter(stream, fieldnames=rows[0].keys())
                writer.writeheader()
                writer.writerows(data)
            try:
                load(broken)
            except ValueError:
                return
            raise AssertionError(f"Accepted invalid comparison: {case}")

        reject(rows[:-1], "missing variant")
        reject(rows + rows[:1], "duplicate variant")
        for field, value in (("environment", "other host"), ("latency_ns", "-1"),
                             ("steals", "-1"), ("efficiency", "999"), ("peak_queued", "0")):
            changed = rows.copy()
            changed[timed] = dict(rows[timed], **{field: value})
            reject(changed, field)


if __name__ == "__main__":
    main(Path(sys.argv[1]))
