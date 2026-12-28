# Contributing

Build and test:

```sh
cmake -S . -B build -DWEDGE_WERROR=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Before opening a pull request:

- Run `clang-format` (version 18) on the files you touched.
- If you changed an executor, the planner or the trie, run the property test for longer:
  `WEDGE_PROPERTY_CASES=50000 build/tests/wedge_tests --gtest_filter='Property.*'`
- If you changed anything that runs on several threads, run the tests with
  `-DWEDGE_SANITIZE=thread`.
- If you claim a speedup, include the JSON that `bench/run.py` wrote before and after.

A bug report is most useful with the query and the smallest input that shows the problem. When the
property test fails it prints both.
