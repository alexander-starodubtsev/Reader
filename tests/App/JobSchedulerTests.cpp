#include "reader/App/JobScheduler.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace {

template <typename Predicate> bool waitFor(Predicate predicate, int timeoutMs = 2000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return predicate();
}

class Gate {
  public:
    void wait() {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this] { return open_; });
    }
    void open() {
        std::lock_guard<std::mutex> lock(mutex_);
        open_ = true;
        cv_.notify_all();
    }

  private:
    std::mutex mutex_;
    std::condition_variable cv_;
    bool open_ = false;
};

} // namespace

TEST(JobSchedulerTests, RunsSubmittedJobsAndReportsCounts) {
    JobScheduler scheduler(2);
    std::atomic<int> executed{0};

    for (int i = 0; i < 8; ++i) {
        const JobId id = scheduler.submit(
            JobSpec{"book", "test", "", JobPriority::P1CurrentNear, [&](JobContext& context) {
                        context.checkpoint();
                        executed.fetch_add(1);
                    }});
        EXPECT_GT(id, 0);
    }

    scheduler.waitIdle();
    EXPECT_EQ(executed.load(), 8);
    EXPECT_EQ(scheduler.pendingCount(), 0U);
    EXPECT_EQ(scheduler.runningCount(), 0U);
    EXPECT_EQ(scheduler.workerCount(), 2U);
}

TEST(JobSchedulerTests, ExecutesForegroundJobsInPriorityOrder) {
    JobScheduler scheduler(1);
    Gate gate;
    std::atomic<bool> blockerStarted{false};

    scheduler.submit(JobSpec{"book", "blocker", "", JobPriority::P2CurrentRest, [&](JobContext&) {
                                 blockerStarted.store(true);
                                 gate.wait();
                             }});
    ASSERT_TRUE(waitFor([&] { return blockerStarted.load(); }));

    std::mutex orderMutex;
    std::vector<int> order;
    auto push = [&](int value, JobPriority priority) {
        scheduler.submit(
            JobSpec{"book", "ordered", "", priority, [&orderMutex, &order, value](JobContext&) {
                        std::lock_guard<std::mutex> lock(orderMutex);
                        order.push_back(value);
                    }});
    };

    push(30, JobPriority::P3OtherBooks);
    push(20, JobPriority::P2CurrentRest);
    push(0, JobPriority::P0UserImmediate);
    push(10, JobPriority::P1CurrentNear);
    ASSERT_TRUE(waitFor([&] { return scheduler.pendingCount() == 4; }));

    gate.open();
    scheduler.waitIdle();

    ASSERT_EQ(order.size(), 4U);
    EXPECT_EQ(order[0], 0);
    EXPECT_EQ(order[1], 10);
    EXPECT_EQ(order[2], 20);
    EXPECT_EQ(order[3], 30);
}

TEST(JobSchedulerTests, KeepsReservedWorkerForForegroundWork) {
    JobScheduler scheduler(2, 1);
    Gate backgroundGate;
    Gate foregroundGate;
    std::atomic<bool> bgStarted{false};
    std::atomic<bool> bgSecondStarted{false};
    std::atomic<bool> fgStarted{false};

    // One low-priority job occupies the single non-reserved worker.
    scheduler.submit(JobSpec{"a", "sync", "bg1", JobPriority::P3OtherBooks, [&](JobContext&) {
                                 bgStarted.store(true);
                                 backgroundGate.wait();
                             }});
    ASSERT_TRUE(waitFor([&] { return bgStarted.load(); }));

    // A second low-priority job must wait even though a worker slot is physically free.
    scheduler.submit(JobSpec{"b", "sync", "bg2", JobPriority::P3OtherBooks, [&](JobContext&) {
                                 bgSecondStarted.store(true);
                                 foregroundGate.wait();
                             }});
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    EXPECT_FALSE(bgSecondStarted.load());

    // Foreground work can use the reserved worker immediately.
    scheduler.submit(JobSpec{"a", "sync", "fg", JobPriority::P0UserImmediate,
                             [&](JobContext&) { fgStarted.store(true); }});
    ASSERT_TRUE(waitFor([&] { return fgStarted.load(); }));
    EXPECT_FALSE(bgSecondStarted.load());

    backgroundGate.open();
    ASSERT_TRUE(waitFor([&] { return bgSecondStarted.load(); }));
    foregroundGate.open();
    scheduler.waitIdle();
}

TEST(JobSchedulerTests, DedupeReplacesLowerPriorityPendingJob) {
    JobScheduler scheduler(1);
    Gate gate;
    std::atomic<bool> blockerStarted{false};
    scheduler.submit(JobSpec{"book", "blocker", "", JobPriority::P2CurrentRest, [&](JobContext&) {
                                 blockerStarted.store(true);
                                 gate.wait();
                             }});
    ASSERT_TRUE(waitFor([&] { return blockerStarted.load(); }));

    std::mutex valueMutex;
    int value = 0;
    auto makeSpec = [&](JobPriority priority, int newValue) {
        return JobSpec{"book", "sync", "range-0-1", priority,
                       [&valueMutex, &value, newValue](JobContext&) {
                           std::lock_guard<std::mutex> lock(valueMutex);
                           value = newValue;
                       }};
    };

    const JobId oldId = scheduler.submit(makeSpec(JobPriority::P2CurrentRest, 1));
    ASSERT_GT(oldId, 0);
    // A less important duplicate must not replace the pending job.
    const JobId keptId = scheduler.submit(makeSpec(JobPriority::P3OtherBooks, 3));
    EXPECT_EQ(keptId, oldId);
    // A more important duplicate replaces it.
    const JobId newId = scheduler.submit(makeSpec(JobPriority::P0UserImmediate, 2));
    ASSERT_GT(newId, 0);
    EXPECT_NE(newId, oldId);
    EXPECT_EQ(scheduler.pendingCount(), 1U);

    gate.open();
    scheduler.waitIdle();
    EXPECT_EQ(value, 2);
}

TEST(JobSchedulerTests, CancellingRunningJobSignalsCheckpointAndRunsReplacement) {
    JobScheduler scheduler(2);
    std::atomic<bool> started{false};
    std::atomic<bool> oldCancelled{false};
    std::atomic<bool> replacementRan{false};

    scheduler.submit(
        JobSpec{"book", "sync", "key", JobPriority::P2CurrentRest, [&](JobContext& context) {
                    started.store(true);
                    try {
                        for (int i = 0; i < 2000; ++i) {
                            context.checkpoint();
                            std::this_thread::sleep_for(std::chrono::milliseconds(1));
                        }
                    } catch (const JobCancelled&) {
                        oldCancelled.store(true);
                        throw;
                    }
                }});
    ASSERT_TRUE(waitFor([&] { return started.load(); }));

    scheduler.submit(JobSpec{"book", "sync", "key", JobPriority::P0UserImmediate,
                             [&](JobContext&) { replacementRan.store(true); }});

    ASSERT_TRUE(waitFor([&] { return oldCancelled.load(); }));
    scheduler.waitIdle();
    EXPECT_TRUE(replacementRan.load());
    EXPECT_EQ(scheduler.runningCount(), 0U);
}

TEST(JobSchedulerTests, CancelsPendingAndMatchingJobs) {
    JobScheduler scheduler(1);
    Gate gate;
    std::atomic<bool> blockerStarted{false};
    scheduler.submit(JobSpec{"book", "blocker", "", JobPriority::P2CurrentRest, [&](JobContext&) {
                                 blockerStarted.store(true);
                                 gate.wait();
                             }});
    ASSERT_TRUE(waitFor([&] { return blockerStarted.load(); }));

    std::atomic<int> ran{0};
    const JobId pendingId = scheduler.submit(JobSpec{
        "book", "sync", "a", JobPriority::P2CurrentRest, [&](JobContext&) { ran.fetch_add(1); }});
    ASSERT_TRUE(scheduler.cancel(pendingId));
    EXPECT_FALSE(scheduler.cancel(pendingId));

    scheduler.submit(JobSpec{"book", "sync", "b", JobPriority::P2CurrentRest,
                             [&](JobContext&) { ran.fetch_add(1); }});
    scheduler.submit(JobSpec{"other", "sync", "c", JobPriority::P2CurrentRest,
                             [&](JobContext&) { ran.fetch_add(100); }});

    const std::size_t cancelled = scheduler.cancelMatching(
        [](const JobInfo& info) { return info.bookId == "book" && info.kind == "sync"; });
    EXPECT_EQ(cancelled, 1U);

    gate.open();
    scheduler.waitIdle();
    EXPECT_EQ(ran.load(), 100);
}

TEST(JobSchedulerTests, ShutdownCancelsWorkAndIsIdempotent) {
    JobScheduler scheduler(2);
    std::atomic<bool> started{false};
    scheduler.submit(
        JobSpec{"book", "sync", "", JobPriority::P2CurrentRest, [&](JobContext& context) {
                    started.store(true);
                    while (true) {
                        context.checkpoint();
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    }
                }});
    ASSERT_TRUE(waitFor([&] { return started.load(); }));

    scheduler.shutdown();
    scheduler.shutdown();
    EXPECT_TRUE(scheduler.isShutdown());
    EXPECT_EQ(scheduler.pendingCount(), 0U);
    EXPECT_EQ(scheduler.runningCount(), 0U);
    EXPECT_EQ(scheduler.submit(
                  JobSpec{"book", "sync", "", JobPriority::P0UserImmediate, [](JobContext&) {}}),
              0U);
}
