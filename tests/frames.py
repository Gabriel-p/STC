"""Internal edit-to-after-paint samples with styling and wrapping varied independently."""

import json
import re

from editor import b, clock, desktop, launch, sleep, wait_for


def collect():
    with desktop() as (v, home):
        text = (b.FIX / "paper/source files/chapter00.tex").read_bytes()
        (home / "paper.tex").write_bytes(text)
        trace = home / "frames"
        v.env.update(STC_TRACE="1")
        for mode in ["normal", "plain", "wrap", "plain-wrap"]:
            for key in ["plain", "wrap"]:
                var = "STC_" + key.upper()
                if key in mode:
                    v.env[var] = "1"
                else:
                    v.env.pop(var, None)
            with trace.open("w") as f, launch(v, home, "paper.tex", f):
                wait_for(lambda: "frame " in trace.read_text(), "first paint")
                sleep(0.15)
                # First paragraph follows section, cross-reference and equation.
                for _ in range(3):
                    v.key("Down")
                sleep(0.12)
                for i in range(106):
                    v.key("BackSpace" if i % 2 else "x")
                    end = clock() + 2
                    while trace.read_text().count("edit us=") <= i:
                        if clock() > end:
                            raise TimeoutError("no edit frame")
                        sleep(0.0005)
                times = [
                    int(n) / 1000
                    for n in re.findall(r"edit us=(\d+)", trace.read_text())
                ][6:]
                assert len(times) == 100
                print(
                    json.dumps(
                        {"mode": mode, "p95_ms": sorted(times)[94], "edit_ms": times}
                    ),
                    flush=True,
                )


if __name__ == "__main__":
    collect()
