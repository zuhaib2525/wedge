#!/usr/bin/env python3
"""Download the benchmark graphs at pinned commits and normalise them.

Every undirected edge is written once as "smaller larger", without self-loops or
duplicates, so a clique query finds each clique exactly once. All systems read
the same files.
"""

import csv
import io
import pathlib
import urllib.request

BASE = "https://raw.githubusercontent.com/benedekrozemberczki"
GEMSEC = f"{BASE}/GEMSEC/0938a6c2366f9d389b3a1af5650c258db5fe5551/data"
MUSAE = f"{BASE}/MUSAE/5f901232957b6c9985d750aac48cda39a4b24285/input/edges"
GRAPHS = {
    "facebook-artist": f"{GEMSEC}/artist_edges.csv",
    "deezer-hr": f"{GEMSEC}/deezer_clean_data/HR_edges.csv",
    "github": f"{MUSAE}/git_edges.csv",
    "wiki-squirrel": f"{MUSAE}/squirrel_edges.csv",
}
HUB_SIZES = (1_000, 2_000, 4_000, 8_000, 16_000, 32_000)
OUTPUT = pathlib.Path(__file__).parent / "data"


def write(name, edges):
    path = OUTPUT / f"{name}.txt"
    path.write_text("".join(f"{a} {b}\n" for a, b in edges))
    print(f"{path}: {len(edges)} edges")


def main():
    OUTPUT.mkdir(exist_ok=True)
    for name, url in GRAPHS.items():
        with urllib.request.urlopen(url) as response:
            rows = csv.reader(io.TextIOWrapper(response, "utf-8"))
            next(rows)
            pairs = {(min(a, b), max(a, b)) for a, b in (map(int, row) for row in rows) if a != b}
        write(name, sorted(pairs))

    # Vertex 0 has an edge to and from everyone. Any two of the triangle's three
    # edge relations join to about n^2 tuples, and there are no triangles at all.
    for n in HUB_SIZES:
        write(f"hub-{n}", [(0, i) for i in range(1, n + 1)] + [(i, 0) for i in range(1, n + 1)])


if __name__ == "__main__":
    main()
