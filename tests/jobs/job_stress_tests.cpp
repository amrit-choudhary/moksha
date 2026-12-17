/**
 * Stress tests for JobSystem and ParallelFor with worker threads: many small jobs, repeated rounds, start/stop churn.
 * Sized to run well under a second in Debug, so every test run repeats them. On web they run inline.
 */

#include <atomic>
#include <cstdint>

#include "moksha/shared/jobs/job_system.h"
#include "moksha/shared/jobs/parallel_for.h"
#include "moksha/test_framework/test_framework.h"

namespace {

ME::Jobs::JobSystemSettings MakeSettings(uint32_t workers, uint32_t queueCapacity, uint32_t backgroundWorkers,
                                         uint32_t backgroundQueueCapacity) {
    ME::Jobs::JobSystemSettings settings;
    settings.workerCount = workers;
    settings.queueCapacity = queueCapacity;
    settings.backgroundWorkerCount = backgroundWorkers;
    settings.backgroundQueueCapacity = backgroundQueueCapacity;
    return settings;
}

void AddOneAtomicJob(void* context) {
    static_cast<std::atomic<int>*>(context)->fetch_add(1, std::memory_order_relaxed);
}

constexpr uint32_t kStressIndices = 4'096;

// Chunks are disjoint, so each index is written by one thread only.
class StressVisits {
   public:
    uint8_t visits[kStressIndices] = {};
};

void VisitRange(void* context, uint32_t begin, uint32_t end) {
    StressVisits* recorder = static_cast<StressVisits*>(context);
    for (uint32_t i = begin; i < end; ++i) {
        ++recorder->visits[i];
    }
}

}  // namespace

TEST(JobStress, ManyTinyJobsThroughASmallQueue) {
    ME::Jobs::JobSystem jobs;
    // A 16-slot queue wraps around often and fills up, so the inline path runs too.
    EXPECT(jobs.Init(MakeSettings(8, 16, 2, 16)));
    std::atomic<int> total{0};
    bool allRounds = true;

    for (int round = 0; round < 20; ++round) {
        ME::Jobs::JobCounter counter;
        for (int i = 0; i < 1'000; ++i) {
            jobs.Submit(&AddOneAtomicJob, &total, &counter);
        }
        jobs.Wait(counter);
        allRounds = allRounds && counter.IsDone() && total.load() == (round + 1) * 1'000;
    }

    EXPECT(allRounds);
    jobs.End();
}

TEST(JobStress, RepeatedParallelForVisitsEachIndexOnce) {
    ME::Jobs::JobSystem jobs;
    EXPECT(jobs.Init(MakeSettings(8, 64, 0, 0)));
    bool allRounds = true;

    for (int round = 0; round < 200; ++round) {
        StressVisits recorder;
        // minChunk 1: as many chunks as there are workers + 1.
        ME::Jobs::ParallelFor(jobs, kStressIndices, 1, &VisitRange, &recorder);
        for (uint32_t i = 0; i < kStressIndices; ++i) {
            allRounds = allRounds && recorder.visits[i] == 1;
        }
    }

    EXPECT(allRounds);
    jobs.End();
}

TEST(JobStress, InitEndChurn) {
    bool allRounds = true;

    for (int round = 0; round < 50; ++round) {
        ME::Jobs::JobSystem jobs;
        allRounds = allRounds && jobs.Init(MakeSettings(4, 64, 1, 8));
        std::atomic<int> total{0};
        for (int i = 0; i < 10; ++i) {
            jobs.Submit(&AddOneAtomicJob, &total, nullptr);
        }
        jobs.SubmitBackground(&AddOneAtomicJob, &total, nullptr);
        jobs.End();  // Runs everything still queued.
        allRounds = allRounds && total.load() == 11;
    }

    EXPECT(allRounds);
}

TEST(JobStress, MixedFrameAndBackgroundOnOneCounter) {
    ME::Jobs::JobSystem jobs;
    EXPECT(jobs.Init(MakeSettings(4, 32, 2, 16)));
    std::atomic<int> total{0};
    bool allRounds = true;

    for (int round = 0; round < 50; ++round) {
        ME::Jobs::JobCounter counter;
        for (int i = 0; i < 4; ++i) {
            allRounds = allRounds && jobs.SubmitBackground(&AddOneAtomicJob, &total, &counter);
        }
        for (int i = 0; i < 100; ++i) {
            jobs.Submit(&AddOneAtomicJob, &total, &counter);
        }
        jobs.Wait(counter);  // Helps with frame jobs, sleeps on the background ones.
        allRounds = allRounds && counter.IsDone() && total.load() == (round + 1) * 104;
    }

    EXPECT(allRounds);
    jobs.End();
}
