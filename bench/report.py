"""Summarize full runs, checking for missing trials and rejected probes."""

import json
import math
import sys
from collections import defaultdict
from pathlib import Path


def rank(values, p):
    return sorted(values)[math.ceil(p * len(values)) - 1]


def summarize(files):
    samples = defaultdict(list)
    peaks = {}
    tex_only = False
    editor_load = defaultdict(int)
    poll = []
    manifests = set()
    pids = set()
    for path in files:
        rows = [json.loads(line) for line in path.read_text().splitlines()]
        meta = rows[0]
        if meta["quick"] or any(row["metric"] == "failure" for row in rows):
            raise ValueError(f"Not a complete full run: {path}")
        task = path.stem.split("-")[-1]
        required = {
            "local": {"open.local.py": 50, "open.local.tex": 50},
            "search": {"top_hits": 1, "query": 100},
            "idle": {"idle": 1},
            "launch": {"process": 100, "launch.small.py": 50, "launch.small.tex": 50},
            "open": {"open.medium.py": 50, "open.medium.tex": 50},
            "editing": {"type": 2000, "switch": 100},
            "loaded": {"type": 2000, "switch": 100, "background": 8},
        }[task]
        if "build" in meta.get("background", []):
            required["type"] = 1000  # STC's own build load runs with small.tex only.
            tex_only = True
        if meta["build"].startswith("STC "):
            required.pop("switch", None)
            if meta.get("trace") and task in {"editing", "loaded"}:
                required["key_paint"] = 4 if "build" in meta.get("background", []) else 8
        for metric, total in required.items():
            matches = [
                r
                for r in rows
                if (r["metric"] == metric or r["metric"].startswith(metric + "."))
                and r.get("trial", 0) >= 0
            ]
            if len(matches) != total:
                raise ValueError(f"{path} expected {total} {metric} records")
        manifests.add((meta["manifest"], meta["build"]))
        if len(manifests) != 1:
            raise ValueError("Mixed builds or fixtures")
        for row in rows[1:]:
            name = row["metric"]
            if name == "idle":
                before, after = row["before"], row["after"]
                if before.keys() != after.keys():
                    raise ValueError("Idle process membership changed")
                for label, ids in (
                    ("Editor", [str(row["pid"])]),
                    ("Process tree", before),
                ):
                    mib = sum(before[k]["pss_kib"] for k in ids) / 1024
                    cpu = (
                        sum(after[k]["cpu_s"] - before[k]["cpu_s"] for k in ids)
                        * 100
                        / row["elapsed"]
                    )
                    private = ""
                    if all("private_kib" in before[k] for k in ids):
                        own = sum(before[k]["private_kib"] for k in ids) / 1024
                        private = f", private {own:.2f} MiB"
                    print(f"{label} PSS {mib:.2f} MiB{private}, CPU {cpu:.3f}% of one CPU")
            if name == "peak_tree":
                peaks[row["file"]] = max(peaks.get(row["file"], 0), row["pss_kib"])
                continue
            if name in ("load", "background"):
                continue
            if name == "editor_load":
                for key in ("scans", "searches_done", "searches_superseded"):
                    editor_load[key] += row[key]
                continue
            if name == "key_paint":
                if len(row["edit_us"]) != row["expected"]:
                    raise ValueError("Missing or stale after-paint event")
                samples[f"gtk.{row['file']}.{task}"].extend(
                    t / 1000 for t in row["edit_us"]
                )
                continue
            if name == "palette_paint":
                samples["palette after-paint (internal)"].extend(t / 1000 for t in row["palette_us"])
                continue
            if row.get("trial", -1) < 0:
                continue
            if name == "process":
                if row["pid"] in pids:
                    raise ValueError("Process reused across launch trials")
                pids.add(row["pid"])
                continue
            if name.startswith("type."):
                name = name.rsplit(".", 1)[0]
            if name.startswith("switch."):
                name = "switch"
            if task == "loaded" and name != "capture":
                name += ".loaded"
            samples[name].append(row["ms"])
            if row["max_poll_ms"]:
                poll.append(row["max_poll_ms"])
    if poll:
        samples["max poll gap per trial"] = poll
    if editor_load:
        print("Editor load: " + ", ".join(f"{v} {k.replace('_', ' ')}" for k, v in editor_load.items()))
    for file, kib in sorted(peaks.items()):
        print(f"Peak process tree PSS with {file}: {kib / 1024:.1f} MiB")
    print("| Metric (ms) | n | p50 | p95 | p99 | Max |")
    print("| --- | ---: | ---: | ---: | ---: | ---: |")
    for name, values in sorted(samples.items()):
        target = {
            "launch": 50,
            "open": 50,
            "type": 1000,
            "gtk": 1000,
            "switch": 50 if tex_only else 100,
            "query": 100,
        }.get(name.split(".")[0])
        if target and len(values) != target:
            raise ValueError(f"{name} requires {target} samples, got {len(values)}")
        stats = [rank(values, p) for p in (0.5, 0.95, 0.99, 1)]
        print(
            f"| {name} | {len(values)} | "
            + " | ".join(f"{x:.2f}" for x in stats)
            + " |"
        )


if __name__ == "__main__":
    summarize([Path(f) for f in sys.argv[1:]])
