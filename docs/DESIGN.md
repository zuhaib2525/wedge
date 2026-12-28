# Design

This document explains why the engine is built the way it is. For how to use it, see the README.

## The problem

Take the query `E(a,b), E(b,c), E(a,c)` over a relation with N rows. The AGM bound says it can have
at most N^1.5 results. A plan made of two-way joins must first compute one pair, say
`E(a,b), E(b,c)`, and that alone can have N² rows. No join order avoids this: on a graph with one hub
connected to everything in both directions, all three pairs are quadratic. The rows of that
intermediate result are paths of length two, also called wedges, which gives the project its name.

A worst-case optimal join never enumerates more than the bound allows. It works on one *variable* at a
time instead of one *relation* at a time.

## Semantics

Queries are conjunctive, over integers, with bag semantics as in SQL: duplicate rows multiply.
Comparisons are limited to `x < y` between variables, which is enough to break symmetry in clique
queries. The AGM bound applies to distinct results, so with duplicate input rows the reported count
may legitimately be larger than the reported bound.

## Data layout

All values go through one sorted dictionary, so the engine only handles dense 32-bit codes. Because the
dictionary is sorted, comparing codes gives the same answer as comparing values, and `<` needs no
decoding.

A relation used by the multiway join is a sorted trie in flat arrays. Level k holds the k-th column with
shared prefixes stored once, plus the offset of each entry's children. For a two-column relation this is
exactly a compressed sparse row graph. The first level also has a dense array from code to position, so
finding a first-column value is one memory access.

Tries are built for each query with an LSD radix sort. Atoms that need the same relation in the same
column order share one.

**Why sorted tries and not hash tries.** Hash tries can be built lazily and avoid the sort. Sorted
arrays let intersections use vector instructions, need no per-node allocation, and make `<` a binary
search. The price is an eager sort of every relation, which dominates very selective queries. The
`lookup` rows in the benchmark show this cost.

## Multiway join

`MultiwayJoin` implements Generic Join. For each variable in the plan's order it:

1. collects the sorted list of values that each relevant relation allows, given what is already bound;
2. cuts those lists to the range that `<` filters allow, by binary search;
3. intersects them, shortest first;
4. checks relations whose *first* column is this variable with one lookup per candidate;
5. recurses for each surviving value.

Step 3 is where the guarantee comes from. An intersection must cost about as much as its *smallest*
input, not the sum of all inputs. Lists of similar length are compared in blocks of four codes with
SSE4.1 or NEON. Beyond a 64:1 size ratio the longer list is searched with galloping instead, so scanning
never costs more than a constant factor over the smaller side.

The innermost variable of a counting query needs only the size of an intersection, so nothing is stored
there.

### Counting independent parts separately

After some variables are bound, the others may split into groups that share no relation and no filter.
In a diamond (`a`-`b`-`c` and `b`-`c`-`d`), once `b` and `c` are fixed the choices for `a` and `d` are
independent. Their counts can be multiplied, so the engine never enumerates pairs.

The planner therefore produces a tree of variables, not a list. When rows are requested instead of a
count, every node has at most one child and the plan is an ordinary order. `--no-split` turns this off, so
its effect can be measured apart from the join algorithm.

## Planning

`agm_bound` solves the dual of the fractional edge cover problem, a vertex packing. The origin is feasible
for the dual, so a small dense simplex needs no first phase. Bland's rule rules out cycling.

The variable order comes from dynamic programming over (unbound variables, bound variables). Binding `v`
after a set `S` costs the expected number of assignments to `S` times the smallest expected fan-out to
`v`. Estimates assume uniform, independent columns and are capped by the AGM bound. The search is
exhaustive, which is why queries are limited to 12 variables. A 12-variable query with 24 atoms plans in
about 30 ms.

The estimates are crude on skewed data. The multiway join tolerates this well: a bad order costs constant
factors, but no order can break the worst-case bound.

## Choosing between strategies

There is also a conventional pipeline of hash joins. It serves as an independent implementation for tests,
as the baseline that isolates the algorithm from everything else, and as the faster option for selective
queries, because building a hash table is cheaper than sorting a trie.

`auto` compares two rough estimates in nanoseconds. The constants came from single-threaded runs on the
benchmark machine: about 40 ns to sort a row into a trie, 7 ns per candidate examined, 15 ns to insert a
row into a hash table and 40 ns per joined tuple.

Hash join estimates can be wrong by orders of magnitude on skewed data. So a hash plan that looks cheaper
runs with a work limit equal to the estimated cost of the multiway plan. If it reaches the limit, its
partial results are dropped and the multiway join starts. A wrong guess costs about one extra multiway
estimate instead of an unbounded amount.

The first design tried hash joins first on every acyclic query. Measurement showed that this made nearly
all of them slower, and it was replaced by the comparison above.

## Parallelism

Workers take ranges of first-variable values from a shared queue. That alone is not enough on real graphs,
where one hub can hold a large share of the work. When a first value has at least 512 second-variable
candidates, the worker splits them into pieces of 64 and puts those back on the queue.

Splitting on the second variable is only correct when it is the root's only child. With several children the
partial sums would have to be multiplied, so those plans are not split below the root.

The queue is a mutex and a condition variable. Tasks are coarse enough that contention does not matter, and
it is much easier to check than a lock-free deque. The hash pipeline does not split heavy rows.

## Errors and limits

- Malformed queries and data throw `QueryError` and `LoadError` with a position.
- Counts are exact or an error. Arithmetic saturates while a query runs and is checked at the end, because a
  later factor of zero can make a huge partial product irrelevant.
- An exception on any worker stops the others and is rethrown to the caller.
- A relation may have up to 2^32 - 2 rows and a database up to 2^32 - 2 distinct values.
- `--rows` holds the whole result in memory. There is no spilling to disk.

The query text and data files are treated as untrusted and both parsers are fuzzed. A valid query can still
be expensive: there is no time limit, so do not expose the engine to untrusted users without one.

## Testing

- **Property test.** Thousands of random databases and queries, with constants, repeated variables, filters,
  duplicates, empty relations and disconnected parts. Every strategy, on one and three threads, is compared
  with a nested-loop evaluator. It also checks that the distinct result never exceeds the AGM bound.
- **Fuzzing.** Any query that parses must print back to itself, and both strategies must agree on its count.
- **Sanitizers.** Address, undefined behaviour and thread, on every push.
- **Planted bugs.** Fifteen deliberate bugs were inserted one at a time. The tests caught fourteen. The other
  one makes the vector kernel advance one block instead of two when both end on the same value, which costs a
  comparison but cannot change a result.

## References

- Atserias, Grohe, Marx. *Size bounds and query plans for relational joins.* FOCS 2008.
- Ngo, Ré, Rudra. *Skew strikes back: new developments in the theory of join algorithms.* SIGMOD Record 2013.
- Veldhuizen. *Leapfrog Triejoin: a simple, worst-case optimal join algorithm.* ICDT 2014.
- Freitag et al. *Adopting worst-case optimal joins in relational database systems.* VLDB 2020.
- Wang, Willsey, Suciu. *Free Join: unifying worst-case optimal and traditional joins.* SIGMOD 2023.
- Olteanu, Závodný. *Size bounds for factorised representations of query results.* TODS 2015.
- Schlegel, Willhalm, Lehner. *Fast sorted-set intersection using SIMD instructions.* ADMS 2011.
