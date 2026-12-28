#!/usr/bin/env python3
"""Validator for docs/gsc-sp-entities/semantic-audit.tsv against classes.tsv."""
import csv
import os
import sys
from collections import Counter

REQUIRED_COLS = [
    "classname", "bsp_count", "maps", "family", "fields_flags", "lifecycle",
    "gsc_evidence", "research_status", "research_code", "gemini_status",
    "gemini_code", "gap", "priority", "regression_test", "confidence",
]
ALLOWED_STATUS = {"OK", "PARTIAL", "MISSING", "BUG", "UNKNOWN"}
ALLOWED_PRIORITY = {"P0", "P1", "P2", "P3", "P4"}
ALLOWED_CONFIDENCE = {"high", "medium", "low"}


def main() -> int:
    repo = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
    classes_path = os.path.join(repo, "docs", "gsc-sp-entities", "classes.tsv")
    audit_path = os.path.join(repo, "docs", "gsc-sp-entities", "semantic-audit.tsv")

    errors = []

    expected = {}
    map_only = []
    with open(classes_path, encoding="utf-8") as f:
        for row in csv.DictReader(f, delimiter="\t"):
            cnt = int(row["bsp"])
            if cnt > 0:
                expected[row["classname"]] = (cnt, row["bsp_by_map"])
            else:
                map_only.append(row["classname"])

    if not os.path.exists(audit_path):
        print(f"FAIL: missing {audit_path}")
        return 1

    seen = {}
    res_counts = Counter()
    gem_counts = Counter()
    prio_counts = Counter()
    fam_counts = Counter()

    with open(audit_path, encoding="utf-8") as f:
        reader = csv.DictReader(f, delimiter="\t")
        if reader.fieldnames != REQUIRED_COLS:
            errors.append(f"Header mismatch: got {reader.fieldnames}, expected {REQUIRED_COLS}")
        for idx, row in enumerate(reader, 2):
            cls = row.get("classname", "").strip()
            if not cls:
                errors.append(f"Line {idx}: empty classname")
                continue
            if cls in seen:
                errors.append(f"Line {idx}: duplicate classname {cls}")
            seen[cls] = row

            for col in REQUIRED_COLS:
                val = (row.get(col) or "").strip()
                if not val:
                    errors.append(f"Line {idx} ({cls}): empty required column '{col}'")

            try:
                cnt = int(row["bsp_count"])
            except ValueError:
                errors.append(f"Line {idx} ({cls}): non-integer bsp_count '{row['bsp_count']}'")
                cnt = -1

            if cls in expected:
                exp_cnt, exp_maps = expected[cls]
                if cnt != exp_cnt:
                    errors.append(f"Line {idx} ({cls}): bsp_count {cnt} != expected {exp_cnt}")
                if row["maps"] != exp_maps:
                    errors.append(f"Line {idx} ({cls}): maps mismatch")

            rs = row["research_status"]
            gs = row["gemini_status"]
            pr = row["priority"]
            cf = row["confidence"]
            if rs not in ALLOWED_STATUS:
                errors.append(f"Line {idx} ({cls}): invalid research_status '{rs}'")
            if gs not in ALLOWED_STATUS:
                errors.append(f"Line {idx} ({cls}): invalid gemini_status '{gs}'")
            if pr not in ALLOWED_PRIORITY:
                errors.append(f"Line {idx} ({cls}): invalid priority '{pr}'")
            if cf not in ALLOWED_CONFIDENCE:
                errors.append(f"Line {idx} ({cls}): invalid confidence '{cf}'")

            if "research:" not in row["research_code"]:
                errors.append(f"Line {idx} ({cls}): research_code missing branch prefix 'research:'")
            if "gemini:" not in row["gemini_code"]:
                errors.append(f"Line {idx} ({cls}): gemini_code missing branch prefix 'gemini:'")

            res_counts[rs] += 1
            gem_counts[gs] += 1
            prio_counts[pr] += 1
            fam_counts[row["family"]] += 1

    missing = sorted(set(expected) - set(seen))
    extra = sorted(set(seen) - set(expected))
    if missing:
        errors.append(f"Missing {len(missing)} BSP classes: {missing[:10]}")
    if extra:
        errors.append(f"Unexpected {len(extra)} non-BSP classes: {extra[:10]}")

    print(f"Expected BSP classes: {len(expected)} (MAP-only excluded: {map_only})")
    print(f"Audited rows:         {len(seen)}")
    print(f"Research statuses:    {dict(sorted(res_counts.items()))}")
    print(f"Gemini statuses:      {dict(sorted(gem_counts.items()))}")
    print(f"Priorities:           {dict(sorted(prio_counts.items()))}")
    print(f"Families ({len(fam_counts)}):        {dict(sorted(fam_counts.items()))}")

    if errors:
        print(f"\nFAIL: {len(errors)} error(s):")
        for e in errors[:25]:
            print("  -", e)
        return 1

    print("\nPASS: semantic-audit.tsv matches classes.tsv (147/147) and all invariants hold.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
