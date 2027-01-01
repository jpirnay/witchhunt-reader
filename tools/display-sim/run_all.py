#!/usr/bin/env python3
"""Builds and runs the whole matrix for one or more SDK trees, and tabulates it.

usage: run_all.py [--sdk TAG=PATH ...] [--walks N] [--len L] [--seed S] [--jobs J] [--no-single] [--summary-only]

--sdk      an SDK checkout and the tag its results go under; repeat it to compare trees (an SDK branch against the
           app's pin). Default: pin=<this repository's freeink-sdk submodule>.

For each tree: every flavour, dual-buffer and with EINK_DISPLAY_SINGLE_BUFFER_MODE, every app variant the tree's API
offers (run_sim.py). The Sticky runs once per controller (SIM_STICKY), because its driver caches its probe in a static.

Writes results/<tag>[-single]-<flavour>[-<variant>].txt (the simulator's lines) and results/summary.txt.
"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import argparse
import os
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import run_sim  # noqa: E402

RESULTS = HERE / "results"


def job(tag: str, root: Path, flavour: str, single: bool, variant: str, args) -> str:
    name = f"{tag}{'-single' if single else ''}-{flavour}{'-' + variant if variant else ''}"
    out = RESULTS / (name + ".txt")
    try:
        exe = run_sim.build(root, flavour, single, HERE / "sim/main.cpp")
    except RuntimeError as error:
        out.write_text("BUILD FAILED\n")
        return f"{name}: build failed\n{error}"
    env = dict(os.environ)
    if variant:
        env["SIM_STICKY"] = variant
    run = subprocess.run([str(exe), "--walks", str(args.walks), "--len", str(args.len), "--seed", str(args.seed)]
                         + (["--power-down"] if args.power_down else []),
                         capture_output=True, text=True, env=env)
    out.write_text(run.stdout + (f"\nEXIT {run.returncode}\n{run.stderr}" if run.returncode else ""))
    return f"{name}: exit {run.returncode}"


def summarize() -> None:
    rows = {}    # (tag, config, board, app) -> dict
    boards = {}  # board -> BOARD line
    other = []
    for path in sorted(RESULTS.glob("*.txt")):
        if path.name == "summary.txt":
            continue
        tag = path.stem.split("-")[0]
        config = "single" if "-single-" in path.name else "dual"
        for line in path.read_text().splitlines():
            parts = [p.strip() for p in line.split(" | ")]
            kind, _, first = parts[0].partition(" ")
            if kind == "BOARD":
                if config == "dual":
                    boards[first] = line
                continue
            if kind not in ("CASE", "A3A", "WALK", "SHRUNK"):
                if line.strip() and not line.startswith(("picco probe", "  ")):
                    other.append(f"{path.name}: {line}")
                continue
            key = (tag, config, first, parts[1])
            row = rows.setdefault(key, {"cases": [], "a3a": [], "walk": "", "shrunk": [], "n": 0})
            if kind == "CASE":
                row["n"] += 1
                if parts[3] != "ok":
                    row["cases"].append(parts[2])
            elif kind == "A3A":
                row["a3a"].append(" | ".join(parts[2:]))
            elif kind == "WALK":
                row["walk"] = parts[3].replace("failed ", "") + "/" + parts[2].split()[1] + (
                    "" if parts[4] == "-" else " (" + parts[4].rstrip("; ") + ")")
            elif kind == "SHRUNK":
                row["shrunk"].append(f"{parts[2]} {parts[3]}  [{parts[4]}]")
    lines = []
    for tag in sorted({k[0] for k in rows}):
        for config in ("dual", "single"):
            lines.append(f"==== {tag}, {config}-buffer build ====")
            lines.append("")
            for (t, cfg, board, app), row in rows.items():
                if t != tag or cfg != config:
                    continue
                failed = ", ".join(row["cases"]) if row["cases"] else "none"
                lines.append(f"{board:26} {app:8} cases failed {len(row['cases'])}/{row['n']}: {failed}")
                lines.append(f"{'':35} walks failed {row['walk']}")
                for text in row["a3a"]:
                    if "n/a" not in text:
                        lines.append(f"{'':35} A3a {text}")
                for text in row["shrunk"]:
                    lines.append(f"{'':35} shrunk {text}")
            lines.append("")
    for text in other:
        lines.append("UNPARSED " + text)
    lines.append("==== boards ====")
    lines.extend(boards.values())
    (RESULTS / "summary.txt").write_text("\n".join(lines) + "\n")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--sdk", action="append", default=[], metavar="TAG=PATH")
    parser.add_argument("--walks", type=int, default=200)
    parser.add_argument("--len", type=int, default=14)
    parser.add_argument("--seed", type=int, default=1067)
    parser.add_argument("--power-down", action="store_true", help="the walks with Sunlight Fading Fix on")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--no-single", action="store_true")
    parser.add_argument("--summary-only", action="store_true")
    args = parser.parse_args()
    trees = {}
    for item in args.sdk or [f"pin={run_sim.DEFAULT_SDK}"]:
        tag, sep, path = item.partition("=")
        if not sep or not tag or "-" in tag:
            sys.exit(f"run_all.py: --sdk wants TAG=PATH with no '-' in the tag, not {item!r}")
        trees[tag] = Path(path)
    RESULTS.mkdir(exist_ok=True)
    if not args.summary_only:
        for old in RESULTS.glob("*.txt"):
            if old.stem.split("-")[0] in trees or old.name == "summary.txt":
                old.unlink()
        jobs = []
        for tag, sdk in trees.items():
            root = run_sim.stage(sdk.resolve(), tag)  # once per tree, before the parallel builds
            for flavour in run_sim.FLAVOURS:
                missing = run_sim.missing_driver(sdk, flavour)
                if missing:
                    print(f"{tag}-{flavour}: left out, this tree has no {missing}")
                    continue
                for single in ([False] if args.no_single else [False, True]):
                    for variant in (["ssd1677", "ssd2677"] if flavour == "sticky" else [""]):
                        jobs.append((tag, root, flavour, single, variant))
        # Two jobs must not build the same objects at once (the Sticky's two variants share a build), so the second
        # variant runs in a later batch.
        seen, first, later = set(), [], []
        for j in jobs:
            key = (j[0], j[2], j[3])
            (later if key in seen else first).append(j)
            seen.add(key)
        for batch in (first, later):
            with ThreadPoolExecutor(max_workers=args.jobs) as pool:
                for text in pool.map(lambda j: job(*j, args), batch):
                    print(text, flush=True)
    summarize()
    print("summary:", RESULTS / "summary.txt")
    return 0


if __name__ == "__main__":
    sys.exit(main())
