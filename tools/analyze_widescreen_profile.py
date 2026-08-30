#!/usr/bin/env python3
"""Summarize a GBARECOMP_KH_WS_PROFILE CSV without external dependencies."""

from __future__ import annotations

import argparse
import csv
from collections import Counter
from pathlib import Path
from typing import Iterable


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Summarize KHRecomp expanded-view scene spans and show the longest "
            "candidate segments for camera/tile-streaming investigation."
        )
    )
    parser.add_argument("profile", type=Path, help="CSV produced by GBARECOMP_KH_WS_PROFILE")
    parser.add_argument(
        "--top", type=int, default=12, help="number of longest spans to show (default: 12)"
    )
    return parser.parse_args()


def as_int(row: dict[str, str], key: str) -> int:
    try:
        return int(row[key], 10)
    except (KeyError, TypeError, ValueError) as exc:
        raise ValueError(f"invalid or missing integer column {key!r}") from exc


def load_rows(path: Path) -> list[dict[str, str]]:
    try:
        with path.open(newline="", encoding="utf-8") as handle:
            reader = csv.DictReader(handle)
            required = {"start_frame", "end_frame", "samples", "policy", "reason"}
            if reader.fieldnames is None or not required.issubset(reader.fieldnames):
                missing = sorted(required.difference(reader.fieldnames or []))
                raise ValueError(f"missing required columns: {', '.join(missing)}")
            rows = list(reader)
    except OSError as exc:
        raise SystemExit(f"cannot read {path}: {exc}") from exc

    for row in rows:
        as_int(row, "start_frame")
        as_int(row, "end_frame")
        as_int(row, "samples")
    return rows


def weighted_counts(rows: Iterable[dict[str, str]], key: str) -> Counter[str]:
    counts: Counter[str] = Counter()
    for row in rows:
        counts[row.get(key, "") or "(empty)"] += as_int(row, "samples")
    return counts


def print_counts(title: str, counts: Counter[str], total: int) -> None:
    print(title)
    for label, samples in counts.most_common():
        percent = (100.0 * samples / total) if total else 0.0
        print(f"  {samples:8d} frames  {percent:6.2f}%  {label}")


def main() -> int:
    args = parse_args()
    if args.top < 1:
        raise SystemExit("--top must be at least 1")

    rows = load_rows(args.profile)
    total = sum(as_int(row, "samples") for row in rows)
    print(f"Profile: {args.profile}")
    print(f"Segments: {len(rows)}")
    print(f"Samples:  {total}")
    print()

    print_counts("Policy", weighted_counts(rows, "policy"), total)
    print()
    print_counts("Reasons", weighted_counts(rows, "reason"), total)
    print()

    candidates = sorted(
        rows,
        key=lambda row: (as_int(row, "samples"), as_int(row, "start_frame")),
        reverse=True,
    )[: args.top]
    print(f"Longest {len(candidates)} spans")
    for row in candidates:
        start = as_int(row, "start_frame")
        end = as_int(row, "end_frame")
        samples = as_int(row, "samples")
        print(
            f"  frames {start:8d}..{end:<8d} samples={samples:<8d} "
            f"policy={row['policy']:<9s} reason={row['reason']}"
        )
        scroll = []
        for bg in range(4):
            lo = row.get(f"bg{bg}_hofs_min", "?")
            hi = row.get(f"bg{bg}_hofs_max", "?")
            vlo = row.get(f"bg{bg}_vofs_min", "?")
            vhi = row.get(f"bg{bg}_vofs_max", "?")
            scroll.append(f"BG{bg} H={lo}..{hi} V={vlo}..{vhi}")
        print("    " + "; ".join(scroll))

    render_samples = sum(
        as_int(row, "samples") for row in rows if row.get("policy") == "render"
    )
    print()
    if render_samples:
        print(
            "Candidate authored-margin coverage exists. Inspect the longest "
            "render spans at room boundaries before enabling any game hook."
        )
    else:
        print(
            "No authored-margin candidate was observed. The captured workload "
            "remained fail-closed; collect representative room gameplay next."
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
