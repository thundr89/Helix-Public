"""Inspect local CoD1 SP GSC, BSP and MAP files without running game code."""
from collections import Counter, defaultdict
from pathlib import Path
import argparse
import re
import struct
import subprocess
import sys


def entities(path):
    data = path.read_bytes()
    if path.suffix.lower() == ".bsp":
        if data[:8] != b"IBSP" + struct.pack("<I", 59):
            raise ValueError(f"{path.name}: expected IBSP 59")
        size, offset = struct.unpack_from("<II", data, 8 + 29 * 8)
        if offset + size > len(data):
            raise ValueError(f"{path.name}: invalid entity lump")
        data = data[offset:offset + size]
    # Only quoted top-level entity fields, never brush or patch contents.
    depth = 0
    for raw in data.splitlines():
        line = raw.strip()
        if line == b"{":
            if depth == 0:
                fields = {}
            depth += 1
        elif line == b"}":
            depth -= 1
            if depth == 0:
                yield fields
        elif depth == 1 and line.startswith(b'"'):
            pair = re.fullmatch(rb'"([^"]+)"\s+"(.*)"', line)
            if pair:
                fields[pair[1].lower()] = pair[2]
    if depth:
        raise ValueError(f"{path.name}: unbalanced entity braces")


def signature(path):
    result = Counter()
    for fields in entities(path):
        name = fields.get(b"classname", b"").lower()
        if name.startswith((b"node_", b"info_vehicle_node", b"actor_", b"trigger_")):
            result[(name, fields.get(b"targetname"), fields.get(b"target"),
                    fields.get(b"spawnflags", b"0"), fields.get(b"animscript"))] += 1
    if not result and path.stem in ("training", "pathfinder", "burnville"):
        raise ValueError(f"{path.name}: no gameplay entities")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("probe", type=Path)
    parser.add_argument("assets", type=Path)
    parser.add_argument("--maps", type=Path, help="directory of SP .map files")
    parser.add_argument("--sites", type=Path, help="write all compiled call sites as TSV")
    parser.add_argument("--docs", type=Path, help="check the shared and SP call tables in docs/gsc")
    args = parser.parse_args()
    probe = args.probe.resolve()
    root = args.assets.resolve()
    maps = args.maps or root / "decompiled maps" / "sp"
    files = sorted(p.relative_to(root).as_posix() for p in root.rglob("*.gsc")
                   if not p.relative_to(root).as_posix().lower().startswith(("maps/mp/", "mp/", "mptype/")))
    bsps = sorted((root / "maps").glob("*.bsp"))
    if not files or not bsps or not maps.is_dir():
        parser.error("expected SP scripts, BSP files and MAP directory")
    calls = defaultdict(Counter)
    sites = ["kind\tname\targc\tsource\tline\tcolumn\treceiver\tthread\tmodule\n"]
    failed = False
    for start in range(0, len(files), 100):
        run = subprocess.run([probe, "inspect", *files[start:start+100]], cwd=root,
                             stdout=subprocess.PIPE, text=True)
        failed |= run.returncode != 0
        for line in run.stdout.splitlines():
            kind, name, count, source, number, column, receiver, thread, module = line.split("\t")
            if args.sites:
                sites.append(line + "\n")
            calls[kind, name.lower()][int(count)] += 1
    if args.sites:
        args.sites.write_text("".join(sites), encoding="utf-8")
    print(f"SP scripts inspected: {len(files)}")
    totals = Counter()
    for (kind, _), counts in calls.items():
        totals[kind] += sum(counts.values())
    print("Compiled sites by kind:", dict(sorted(totals.items())))
    for (kind, name), counts in sorted(calls.items()):
        if kind not in ("local", "far"):
            print(kind, name, "argc:sites", " ".join(f"{n}:{counts[n]}" for n in sorted(counts)))
    if args.docs:
        documented = set()
        for filename, heading in (("README.md", "## 5."), ("hxcod_sp_gsc.md", "## 3.")):
            text = (args.docs / filename).read_text(encoding="utf-8")
            section = text.partition("\n" + heading)[2].partition("\n## ")[0]
            names = set(re.findall(r"^\| \x60([^\x60]+)\x60 \|", section.lower(), re.M))
            if not names:
                parser.error(f"no call table in {filename} {heading}")
            documented.update(names)
        observed = {name for kind, name in calls if kind in ("named", "method", "builtin")}
        events = observed & {"waittill", "waittillmatch", "notify", "endon"}
        observed -= events
        print("VM event methods:", ", ".join(sorted(events)))
        print("Distinct observed/documented names:", len(observed), len(documented))
        for label, diff in (("Undocumented", observed - documented),
                            ("Not observed", documented - observed)):
            print(label, len(diff), *sorted(diff))
            failed |= bool(diff)
    unresolved = defaultdict(set)
    linked = pairs = 0
    missing = []
    for bsp in bsps:
        script = bsp.with_suffix(".gsc").relative_to(root).as_posix()
        source = maps / bsp.with_suffix(".map").name
        compiled = signature(bsp)
        if source.is_file():
            authored = signature(source)
            pairs += 1
            print(bsp.stem, "BSP/MAP selected entities", sum(compiled.values()), sum(authored.values()),
                  "BSP-only/MAP-only signatures", sum((compiled-authored).values()), sum((authored-compiled).values()))
        else:
            missing.append(bsp.stem)
            print(bsp.stem, "no matching MAP")
        run = subprocess.run([probe, "link", script], cwd=root, text=True, stderr=subprocess.PIPE)
        linked += run.returncode == 0
        for line in run.stderr.splitlines():
            match = re.search(r"unresolved GSC (.*?): (\w+)", line)
            if match:
                unresolved[match.groups()].add(bsp.stem)
            elif not line.startswith("link:"):
                print(line, file=sys.stderr)
        if run.returncode and "failed" not in run.stderr:
            print(script, "probe failed", run.returncode, file=sys.stderr)
    print(f"MAP pairs: {pairs}/{len(bsps)}. Strict linked roots: {linked}/{len(bsps)}.")
    print(f"Unresolved names by call kind: {len(unresolved)}")
    for (kind, name), roots in sorted(unresolved.items()):
        print(kind, name, len(roots), ",".join(sorted(roots)))
    return int(failed or linked != len(bsps) or bool(missing))


if __name__ == "__main__":
    sys.exit(main())
