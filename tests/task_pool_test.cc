#include "wedge/task_pool.h"

#include <gtest/gtest.h>

#include <atomic>
#include <stdexcept>

namespace wedge {
namespace {

TEST(TaskQueue, RunsTasksAddedByOtherTasks) {
  for (int round = 0; round < 200; ++round) {
    TaskQueue<int> queue({10});
    std::atomic<int> leaves{0};
    run_workers(4, [&](unsigned) {
      queue.drain([&](int depth) {
        if (depth == 0) {
          ++leaves;
          return;
        }
        queue.push(depth - 1);
        if (depth % 2 == 0) queue.push(depth - 1);
      });
    });
    queue.rethrow();
    ASSERT_EQ(leaves, 32);
  }
}

TEST(TaskQueue, ReportsTheFirstExceptionAndStops) {
  std::deque<int> tasks(1000, 0);
  tasks.front() = 1;
  TaskQueue<int> queue(tasks);
  run_workers(4, [&](unsigned) {
    queue.drain([](int task) {
      if (task == 1) throw std::runtime_error("boom");
    });
  });
  EXPECT_THROW(queue.rethrow(), std::runtime_error);
}

TEST(TaskQueue, CancelDropsQueuedAndLaterTasks) {
  TaskQueue<int> queue({1, 2, 3});
  int runs = 0;
  queue.drain([&](int) {
    ++runs;
    queue.cancel();
    queue.push(4);
  });
  queue.rethrow();
  EXPECT_EQ(runs, 1);
}

TEST(TaskQueue, EmptyQueueReturnsAtOnce) {
  TaskQueue<int> queue({});
  run_workers(3, [&](unsigned) { queue.drain([](int) { FAIL(); }); });
}

}  // namespace
}  // namespace wedge
