"""Advisory CRAP proxy: separate exact-source GCC harness evidence."""
import argparse
import gzip
import hashlib
import importlib.metadata
import json
import subprocess
from collections import defaultdict
from pathlib import Path

import lizard


def metric(cc, counts, kind):
    if not counts:
        return dict(covered=0, opportunities=0, coverage_kind="unknown", crap=None)
    n = len(counts)
    h = sum(v > 0 for v in counts)
    return dict(covered=h, opportunities=n, coverage_kind=kind,
                crap=cc ** 2 * (1 - h / n) ** 3 + cc)


def match_body(body, name, sources, units):
    """Require one complete compiler span matching one original function."""
    if len(body) < 30 or "{" not in body or not body.endswith("}"):
        return None
    found = []
    for path, source in sources.items():
        i = source.find(body)
        if i < 0 or source.find(body, i + 1) >= 0:
            continue
        sl = source.count("\n", 0, i) + 1
        el = source.count("\n", 0, i + len(body) - 1) + 1
        for u in units[path]:
            if (u.name.split("::")[-1] == name.split("::")[-1]
                    and u.start_line <= sl <= u.start_line + 2 and u.end_line == el):
                found.append((path, u.start_line, u.end_line, u.name))
    return found[0] if len(found) == 1 else None


def report(root, raw):
    paths = subprocess.check_output(["git", "ls-files", "-z", "fancontrol"], cwd=root).decode().split("\x00")
    sources = {p: (root / p).read_text(encoding="utf-8-sig") for p in paths
               if Path(p).parent == Path("fancontrol") and Path(p).suffix in (".h", ".cpp")}
    units = {p: lizard.analyze_file(str(root / p)).function_list for p in sources}
    all_units = {(p, u.start_line, u.end_line, u.name): u.cyclomatic_complexity
                 for p, functions in units.items() for u in functions}
    evidence = defaultdict(list)
    files = sorted(raw.rglob("*.gcov.json.gz"))
    if not files:
        raise ValueError("no gcov data")
    # Keep each compiler/harness observation separate; no cross-layout union.
    for gz in files:
        doc = json.loads(gzip.decompress(gz.read_bytes()))
        for f in doc["files"]:
            fp = Path(f["file"])
            if not fp.is_absolute():
                fp = Path(doc["current_working_directory"]) / fp
            fp = fp.resolve()
            direct = str(fp.relative_to(root)) if fp.is_relative_to(root) else ""
            capture = gz.parent / (fp.name + ".source")
            if direct in sources:
                source = sources[direct]
            elif capture.is_file():
                source = capture.read_text()
            else:
                continue
            lines = source.splitlines(keepends=True)
            for g in f["functions"]:
                start, end = g["start_line"], g["end_line"]
                if not 1 <= start <= end <= len(lines):
                    continue
                a = sum(map(len, lines[:start-1])) + g["start_column"] - 1
                b = sum(map(len, lines[:end-1])) + g["end_column"]
                body = source[a:b]
                name = g["demangled_name"].split("(")[0]
                if direct in sources:
                    # Direct header attribution permits short/template functions.
                    matches = [k for k in all_units if k[0] == direct and k[1] <= start <= k[1]+2
                               and k[2] == end and k[3].split("::")[-1] == name.split("::")[-1]]
                    key = matches[0] if len(matches) == 1 else None
                else:
                    key = match_body(body, name, sources, units)
                if key is None:
                    continue
                measured = [l for l in f["lines"] if l.get("function_name") == g["name"]
                            and start <= l["line_number"] <= end]
                branches = [b["count"] for l in measured for b in l["branches"] if not b["throw"]]
                counts = branches or [l["count"] for l in measured]
                evidence[key].append(dict(harness=fp.name, instance=g["demangled_name"],
                    provenance="direct" if direct in sources else "exact-extraction",
                    body_sha=hashlib.sha256(body.encode()).hexdigest(),
                    **metric(all_units[key], counts, "branch" if branches else "line")))
    entries = []
    for k, cc in all_units.items():
        p, start, end, name = k
        observations = sorted(evidence[k], key=lambda r: (r["harness"], r["instance"], r["body_sha"], r["opportunities"], r["covered"]))
        # Worst observed proxy, not a whole-program coverage or combined metric.
        measured = [o["crap"] for o in observations if o["crap"] is not None]
        entries.append(dict(path=p, start=start, end=end, name=name, cc=cc,
                            observations=observations, worst_observed_crap=max(measured) if measured else None))
    if not any(r["worst_observed_crap"] is not None for r in entries):
        raise ValueError("no attributable function coverage")
    entries.sort(key=lambda r: (r["worst_observed_crap"] is None, -(r["worst_observed_crap"] or 0), r["path"], r["start"]))
    return dict(source_sha=subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=root, text=True).strip(),
                gcc=subprocess.check_output(["/usr/bin/g++", "-dumpfullversion"], text=True).strip(),
                lizard=importlib.metadata.version("lizard"), scope=sorted(sources), entries=entries)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--root", type=Path, required=True)
    p.add_argument("--raw", type=Path, required=True)
    p.add_argument("--output", type=Path, required=True)
    a = p.parse_args()
    data = report(a.root.resolve(), a.raw)
    a.output.write_text(json.dumps(data, indent=2) + "\n")
    entries = data["entries"]
    print("Source", data["source_sha"], "functions", len(entries),
          "unknown", sum(r["worst_observed_crap"] is None for r in entries),
          "worst observed >30", sum((r["worst_observed_crap"] or 0) > 30 for r in entries))
    for r in entries[:15]:
        print(r["path"], r["name"], "CC", r["cc"], "CRAP", r["worst_observed_crap"])


if __name__ == "__main__":
    main()
