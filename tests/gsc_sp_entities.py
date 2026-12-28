"""Static SP entity inventory. No VM execution and no retail asset copies."""
import argparse
from collections import Counter, defaultdict
from decimal import Decimal
from pathlib import Path
import re

from gsc_sp_corpus import entities


def types(vm):
    text = vm.read_text(encoding="utf-8")
    keys = {}
    for kind in ("int", "float"):
        table = re.findall(r"\b" + kind + r"_keys\[\]\s*=\s*\{([^}]+)\}", text)
        if len(table) != 1:
            raise ValueError(f"{vm}: expected one {kind}_keys table")
        for key in re.findall(r'"(\w+)"', table[0].lower()):
            if key in keys:
                raise ValueError(f"{vm}: ambiguous key {key}")
            keys[key] = kind
    return keys


def inventory(path):
    for fields in entities(path):
        yield {k.decode("latin1"): v.decode("latin1") for k, v in fields.items()}


def label(e):
    return e.get("classname", "").lower() or "(missing)"


def write(out, filename, header, rows):
    with (out / filename).open("w", encoding="utf-8", newline="\n") as f:
        print(header, file=f)
        for row in rows:
            print(*row, sep="\t", file=f)


def scan(assets, peer, out):
    local = types(Path(__file__).resolve().parents[1] / "src/cod/gsc/vm.c")
    other = types(peer / "src/cod/gsc/vm.c")
    classes = defaultdict(Counter)
    keys = defaultdict(Counter)
    spawners = Counter()
    groups = []
    chains = []
    traversal = Counter()
    bsps = sorted((assets / "maps").glob("*.bsp"))
    if not bsps:
        raise ValueError("No map roots")
    for bsp in bsps:
        name = bsp.stem
        targets = defaultdict(list)
        starts = Counter()
        for source, path in (("bsp", bsp), ("map", assets / "decompiled maps/sp" / (name + ".map"))):
            for e in inventory(path):
                cls = label(e)
                c = classes[cls]
                c[source] += 1
                c[source, name] += 1
                for key, v in e.items():
                    data = keys[key]
                    data[source] += 1
                    if source != "bsp":
                        continue
                    data["map", name] += 1
                    if re.fullmatch(r"[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?", v.strip()):
                        n = Decimal(v)
                        data["fraction" if n != n.to_integral_value() else "integer"] += 1
                    else:
                        data["other"] += 1
                if source != "bsp":
                    continue
                if cls.startswith("actor_") and int(e.get("spawnflags") or 0) & 1:
                    spawners[name] += "count" not in e
                    c["spawners"] += 1
                    c["absent"] += "count" not in e
                if cls == "node_negotiation_begin":
                    traversal[name, e.get("animscript") or "(missing)"] += 1
                if cls == "trigger_friendlychain":
                    starts[e.get("target", "")] += 1
                if e.get("targetname"):
                    targets[e["targetname"]].append(e)
        for start, count in sorted(starts.items()):
            hits = targets.get(start, [])
            edges = ",".join(label(e) + "->" + (e.get("target") or "-") for e in hits)
            chains.append((name, start, count, len(hits), edges or "-"))
        for target, nodes in sorted(targets.items()):
            if len(nodes) > 1 and any(label(e).startswith("node_") for e in nodes):
                groups.append((name, target, len(nodes), sum(bool(e.get("target")) for e in nodes),
                               ",".join(sorted(label(e) for e in nodes))))

    out.mkdir(parents=True, exist_ok=True)
    names = [p.stem for p in bsps]
    write(out, "classes.tsv", "classname\tbsp\tmap\tspawners\tmissing_count\tbsp_by_map\tmap_by_map",
          ((cls, c["bsp"], c["map"], c["spawners"], c["absent"],
            *(",".join(f"{m}:{c[src,m]}" for m in names if c[src,m]) or "-" for src in ("bsp", "map")))
           for cls, c in sorted(classes.items())))
    write(out, "keys.tsv", "key\tbsp\tmap\tinteger\tfraction\tother\tresearch_table\tpeer_table\tbsp_maps",
          ((k, keys[k]["bsp"], keys[k]["map"], keys[k]["integer"], keys[k]["fraction"],
            keys[k]["other"], local.get(k, "-"), other.get(k, "-"),
            ",".join(m for m in names if keys[k]["map",m]) or "-")
           for k in sorted(set(keys) | set(local) | set(other))))
    write(out, "chain-starts.tsv", "map\ttarget\ttriggers\tmatching_entities\tbsp_order", chains)
    write(out, "traversal.tsv", "map\tanimscript\tbegin_nodes",
          ((m, script, count) for (m, script), count in sorted(traversal.items())))
    write(out, "shared-targets.tsv", "map\ttargetname\tentities\twith_target\tclasses", groups)
    write(out, "spawners.tsv", "map\tactor_spawners_without_count", sorted(spawners.items()))
    print("BSP/MAP pairs", len(bsps), "BSP classes", sum(bool(c["bsp"]) for c in classes.values()),
          "BSP fields", sum(bool(c["bsp"]) for c in keys.values()))
    print("Actor spawners without count", sum(spawners.values()), "in", sum(bool(v) for v in spawners.values()), "maps")
    print("Shared targetname groups containing a node", len(groups))
    print("Peer-only numeric keys", sorted(other.keys() - local.keys()))
    print("Different numeric types", sorted(k for k in local.keys() & other.keys() if local[k] != other[k]))
    print("Research int fields with fractional values", [(k, keys[k]["fraction"]) for k in sorted(local)
                                                         if local[k] == "int" and keys[k]["fraction"]])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("assets", type=Path)
    parser.add_argument("peer", type=Path, help="second Helix-Public worktree")
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    scan(args.assets, args.peer, args.out)
