# Development log

## 2026-12-28

- First version of the engine: parser, sorted tries, multiway join, hash join pipeline, planner.
- The hash cost estimate included relations that had not been joined yet and came out about 20 times too low.
  Estimates for partial joins now only use the relations joined so far.
- Dropped the plan to try hash joins first on every acyclic query. Measured on three graphs, it lost on every
  shape except very selective ones. Both strategies now have a cost estimate in nanoseconds, and hash
  joins only run first when theirs is lower, with a work limit.
- Planted fifteen bugs to check the tests. The first attempt was meaningless because one test was already
  failing. From a passing baseline, fourteen were caught; the fifteenth cannot change a result.
- Review found that a count could be reported as too large although a later factor was zero. Arithmetic now
  saturates and is checked once at the end.
- The switch to galloping search was a guess of 32:1. The microbenchmark puts the crossover near 128:1, but
  whole queries are flat from 16:1 to 128:1. Set to 64:1.
- Benchmarked against DuckDB and Kùzu. Two results to act on: selective lookups pay for indexing whole
  relations, and one 4-cycle is slower with independent counting than without.
