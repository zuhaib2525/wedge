#!/usr/bin/env python3
"""Print the README's benchmark tables from a results file written by run.py."""

import json
import statistics
import sys

SYSTEMS = ("wedge", "wedge, no split", "duckdb", "kuzu")


def cell(result):
    if result is None:
        return ""
    if "failure" in result:
        return result["failure"]
    seconds = statistics.median(result["seconds"])
    return f"{seconds * 1000:.1f}" if seconds < 0.1 else f"{seconds * 1000:,.0f}"


def main():
    report = json.load(open(sys.argv[1]))
    index = {(r["graph"], r["pattern"], r["threads"], r["system"]): r for r in report["results"]}
    keys = list(dict.fromkeys(k[:3] for k in index))
    threads = max(k[2] for k in keys)

    print(f"Median of {len(report['results'][0]['seconds'])} runs in milliseconds, "
          f"{threads} threads.\n")
    print("| Graph | Pattern | Matches | wedge | wedge, no split | DuckDB | Kùzu |")
    print("| --- | --- | ---: | ---: | ---: | ---: | ---: |")
    for graph, pattern, t in keys:
        if graph.startswith("hub-") or t != threads:
            continue
        row = [index.get((graph, pattern, t, s)) for s in SYSTEMS]
        print(f"| {graph} | {pattern} | {row[0]['count']:,} | " + " | ".join(map(cell, row)) + " |")

    print("\nTriangles on the hub graph, one thread, milliseconds.\n")
    print("| Edges | wedge | wedge work | DuckDB | Kùzu |")
    print("| ---: | ---: | ---: | ---: | ---: |")
    for graph, pattern, t in keys:
        if not graph.startswith("hub-"):
            continue
        row = {s: index.get((graph, pattern, t, s)) for s in SYSTEMS}
        print(f"| {2 * int(graph[4:]):,} | {cell(row['wedge'])} | {row['wedge']['work']:,} | "
              f"{cell(row['duckdb'])} | {cell(row['kuzu'])} |")


if __name__ == "__main__":
    main()
