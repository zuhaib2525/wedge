#!/usr/bin/env python3
"""Time wedge against DuckDB and Kuzu and write every measurement to a JSON file.

A run includes building all tries or hash tables from in-memory tables. It does not
include reading files. Kuzu is the exception: it stores graphs with a sorted
adjacency index, which it builds while loading, so its times leave that out.
"""

import argparse
import json
import os
import pathlib
import platform
import re
import shutil
import statistics
import subprocess
import tempfile
import threading
import time

import duckdb
import kuzu

HERE = pathlib.Path(__file__).parent
REAL_GRAPHS = ("facebook-artist", "github", "deezer-hr", "wiki-squirrel")

# Each pattern is a list of edges between variables.
PATTERNS = {
    "triangle": ["ab", "bc", "ac"],
    "4-clique": ["ab", "ac", "ad", "bc", "bd", "cd"],
    "diamond": ["ab", "ac", "bc", "bd", "cd"],
    "4-cycle": ["ab", "bc", "cd", "ad"],
    "3-path": ["ab", "bc", "cd"],
    "lookup": ["5b", "bc"],
}


def wedge_query(edges):
    return "Q(*) :- " + ", ".join(f"E({e[0]},{e[1]})" for e in edges) + "."


def sql_query(edges):
    seen, where = {}, []
    for i, edge in enumerate(edges):
        for column, variable in zip("sd", edge):
            place = f"e{i}.{column}"
            if variable.isdigit():
                where.append(f"{place} = {variable}")
            elif variable in seen:
                where.append(f"{seen[variable]} = {place}")
            else:
                seen[variable] = place
    tables = ", ".join(f"e e{i}" for i in range(len(edges)))
    return f"SELECT count(*) FROM {tables} WHERE {' AND '.join(where)}"


def cypher_query(edges):
    def node(v):
        return "(:V {id: 5})" if v.isdigit() else f"({v}:V)"

    pattern = ", ".join(f"{node(e[0])}-[:E]->{node(e[1])}" for e in edges)
    return f"MATCH {pattern} RETURN count(*)"


def run_wedge(binary, graph, edges, threads, repeats, timeout, extra=()):
    command = [binary, "--load", f"E={HERE}/data/{graph}.txt", "--threads", str(threads),
               "--repeat", str(repeats), "--explain", *extra, wedge_query(edges)]
    try:
        done = subprocess.run(command, capture_output=True, text=True, check=True,
                              timeout=timeout * repeats)
    except subprocess.TimeoutExpired:
        return {"failure": "timed out"}
    prepare = [float(x) for x in re.findall(r"^prepare +(\S+)", done.stderr, re.M)]
    join = [float(x) for x in re.findall(r"^join +(\S+)", done.stderr, re.M)]
    return {
        "seconds": [p + j for p, j in zip(prepare, join)],
        "prepare": prepare,
        "count": int(done.stdout),
        "work": int(re.search(r"^work +(\d+)", done.stderr, re.M)[1]),
    }


class Failed(Exception):
    pass


def repeat(execute, repeats):
    seconds, count = [], None
    for _ in range(repeats):
        start = time.perf_counter()
        try:
            count = execute()
        except Failed as failure:
            return {"failure": str(failure)}
        seconds.append(time.perf_counter() - start)
    return {"seconds": seconds, "count": count}


class DuckDb:
    def __init__(self, graph, timeout, memory):
        self.timeout = timeout
        self.connection = duckdb.connect()
        self.connection.execute(f"SET memory_limit = '{memory}GB'")
        self.connection.execute(
            "CREATE TABLE e AS SELECT * FROM read_csv(?, delim=' ', header=false, "
            "columns={'s': 'INTEGER', 'd': 'INTEGER'})", [f"{HERE}/data/{graph}.txt"])

    def run(self, edges, threads, repeats):
        self.connection.execute(f"SET threads = {threads}")

        def execute():
            timer = threading.Timer(self.timeout, self.connection.interrupt)
            timer.start()
            try:
                return self.connection.execute(sql_query(edges)).fetchone()[0]
            except duckdb.InterruptException:
                raise Failed("timed out")
            except duckdb.OutOfMemoryException:
                raise Failed("out of memory")
            finally:
                timer.cancel()

        return repeat(execute, repeats)


class Kuzu:
    def __init__(self, graph, timeout, memory):
        self.directory = tempfile.mkdtemp()
        self.database = kuzu.Database(f"{self.directory}/db",
                                      buffer_pool_size=int(memory * 2**30))
        self.connection = kuzu.Connection(self.database)
        self.connection.set_query_timeout(int(timeout * 1000))
        source = HERE / "data" / f"{graph}.txt"
        vertices = sorted({v for line in source.open() for v in map(int, line.split())})
        nodes = pathlib.Path(self.directory) / "nodes.csv"
        nodes.write_text("".join(f"{v}\n" for v in vertices))
        edges = pathlib.Path(self.directory) / "edges.csv"
        shutil.copy(source, edges)
        self.connection.execute("CREATE NODE TABLE V(id INT64 PRIMARY KEY)")
        self.connection.execute("CREATE REL TABLE E(FROM V TO V)")
        self.connection.execute(f"COPY V FROM '{nodes}' (HEADER=false)")
        self.connection.execute(f"COPY E FROM '{edges}' (HEADER=false, DELIM=' ')")

    def run(self, edges, threads, repeats):
        self.connection.set_max_threads_for_exec(threads)

        def execute():
            try:
                return self.connection.execute(cypher_query(edges)).get_next()[0]
            except RuntimeError as error:
                if "nterrupt" in str(error):
                    raise Failed("timed out")
                if "buffer manager" in str(error).lower():
                    raise Failed("out of memory")
                raise

        return repeat(execute, repeats)

    def close(self):
        self.connection.close()
        self.database.close()
        shutil.rmtree(self.directory)


def processor():
    if platform.system() == "Darwin":
        return subprocess.check_output(["sysctl", "-n", "machdep.cpu.brand_string"],
                                       text=True).strip()
    return re.search(r"model name\s*: (.*)", pathlib.Path("/proc/cpuinfo").read_text())[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--wedge", default=HERE.parent / "build" / "wedge")
    parser.add_argument("--output", type=pathlib.Path, required=True)
    parser.add_argument("--repeats", type=int, default=5)
    parser.add_argument("--timeout", type=float, default=60, help="seconds per run")
    parser.add_argument("--memory", type=float, default=3,
                        help="GB that DuckDB and Kuzu may each use before spilling or failing")
    parser.add_argument("--threads", type=int, nargs="+", default=[1, os.cpu_count()])
    args = parser.parse_args()

    report = {
        "machine": {"cpu": processor(), "logical_cpus": os.cpu_count(),
                    "system": platform.platform()},
        "versions": {"duckdb": duckdb.__version__, "kuzu": kuzu.__version__},
        "timeout": args.timeout,
        "memory_gb": args.memory,
        "results": [],
    }

    def record(graph, pattern, system, threads, result):
        report["results"].append({"graph": graph, "pattern": pattern, "system": system,
                                  "threads": threads, **result})
        shown = result.get("failure") or f"{statistics.median(result['seconds']):.4f} s"
        print(f"{graph:16} {pattern:9} {system:15} {threads} thread(s)  {shown}", flush=True)
        args.output.write_text(json.dumps(report, indent=1) + "\n")

    def measure(graph, patterns, thread_counts):
        duck = DuckDb(graph, args.timeout, args.memory)
        graph_db = Kuzu(graph, args.timeout, args.memory)
        for pattern in patterns:
            edges = PATTERNS[pattern]
            for threads in thread_counts:
                counts = set()
                for system, run in (
                    ("wedge", lambda: run_wedge(args.wedge, graph, edges, threads, args.repeats,
                                                args.timeout)),
                    ("wedge, no split", lambda: run_wedge(args.wedge, graph, edges, threads,
                                                          args.repeats, args.timeout,
                                                          ["--no-split"])),
                    ("duckdb", lambda: duck.run(edges, threads, args.repeats)),
                    ("kuzu", lambda: graph_db.run(edges, threads, args.repeats)),
                ):
                    result = run()
                    record(graph, pattern, system, threads, result)
                    if "count" in result:
                        counts.add(result["count"])
                if len(counts) > 1:
                    raise SystemExit(f"systems disagree on {graph} {pattern}: {counts}")
        graph_db.close()

    for graph in REAL_GRAPHS:
        measure(graph, PATTERNS, args.threads)
    hubs = sorted((HERE / "data").glob("hub-*.txt"), key=lambda p: int(p.stem[4:]))
    for path in hubs:
        measure(path.stem, ["triangle"], [1])


if __name__ == "__main__":
    main()
