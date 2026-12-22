"""Summarize internal GTK timings and flag incomplete sessions."""

import json
import sys
from collections import defaultdict
from pathlib import Path

from report import rank


def describe(path):
    rows = [json.loads(line) for line in path.read_text().splitlines()]
    meta = rows[0]
    if (
        not meta.get("trace")
        or meta.get("quick")
        or meta.get("task") not in {"editing", "loaded"}
    ):
        raise ValueError("Expected a full traced editing or loaded suite")
    by_file = defaultdict(list)
    for row in rows:
        if row["metric"] == "key_paint":
            values = row["edit_us"]
            if len(values) != 250:
                raise ValueError("Unmatched edit and paint counts")
            by_file[row["file"]].extend(t / 1000 for t in values)
    for name in ("small.py", "small.tex"):
        samples = by_file[name]
        if len(samples) != 1000:
            raise ValueError("Missing trials")
        print(
            meta["build"],
            meta["task"],
            name,
            "p50/p95/p99/max (ms)",
            *[rank(samples, q) for q in [0.5, 0.95, 0.99, 1]],
            "second in burst above 20 ms",
            sum(t > 20 for t in samples[1::10]),
            "of",
            sum(t > 20 for t in samples),
            "slow edits",
        )


if __name__ == "__main__":
    for arg in sys.argv[1:]:
        describe(Path(arg))
