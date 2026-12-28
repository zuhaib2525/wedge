#pragma once

#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace wedge {

// A queue of coarse tasks that may add further tasks while they run. A mutex is
// enough because each task does far more work than a lock costs.
template <typename Task>
class TaskQueue {
 public:
  explicit TaskQueue(std::deque<Task> tasks) : tasks_(std::move(tasks)) {}

  // Only valid from inside a running task.
  void push(Task task) {
    {
      const std::lock_guard lock(mutex_);
      if (stopped_) return;
      tasks_.push_back(std::move(task));
    }
    ready_.notify_one();
  }

  // Runs `work(task)` until every task, including those added on the way, has
  // finished. The first exception stops all workers and is kept for rethrow().
  template <typename Work>
  void drain(Work&& work) {
    while (std::optional<Task> task = take()) {
      try {
        work(*task);
      } catch (...) {
        stop(std::current_exception());
      }
      finish();
    }
  }

  void cancel() { stop(nullptr); }

  void rethrow() const {
    if (error_) std::rethrow_exception(error_);
  }

 private:
  std::optional<Task> take() {
    std::unique_lock lock(mutex_);
    ready_.wait(lock, [&] { return !tasks_.empty() || running_ == 0; });
    if (tasks_.empty()) return std::nullopt;
    Task task = std::move(tasks_.front());
    tasks_.pop_front();
    ++running_;
    return task;
  }

  void finish() {
    const std::lock_guard lock(mutex_);
    if (--running_ == 0 && tasks_.empty()) ready_.notify_all();
  }

  void stop(std::exception_ptr error) {
    const std::lock_guard lock(mutex_);
    stopped_ = true;
    tasks_.clear();
    if (!error_) error_ = std::move(error);
  }

  std::mutex mutex_;
  std::condition_variable ready_;
  std::deque<Task> tasks_;
  std::size_t running_ = 0;
  bool stopped_ = false;
  std::exception_ptr error_;
};

// Calls `body(worker_index)` on `threads` threads, including the caller's.
// std::jthread would do this for us but is still missing from Apple's libc++.
template <typename Body>
void run_workers(unsigned threads, Body&& body) {
  struct Workers {
    std::vector<std::thread> threads;
    ~Workers() {
      for (std::thread& t : threads) t.join();
    }
  } workers;
  workers.threads.reserve(threads);
  for (unsigned i = 1; i < threads; ++i) workers.threads.emplace_back([&body, i] { body(i); });
  body(0U);
}

}  // namespace wedge
