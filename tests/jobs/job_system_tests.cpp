/**
 * Tests for JobSystem, inline (0 workers) and with worker threads.
 */

#include <atomic>
#include <cstdint>
#include <thread>

#include "moksha/shared/jobs/job_system.h"
#include "moksha/test_framework/test_framework.h"

namespace {

// Settings for a test JobSystem: frame workers and queue, optional background workers and queue.
ME::Jobs::JobSystemSettings MakeSettings(uint32_t workers, uint32_t queueCapacity, uint32_t backgroundWorkers = 0,
                                         uint32_t backgroundQueueCapacity = 64) {
    ME::Jobs::JobSystemSettings settings;
    settings.workerCount = workers;
    settings.queueCapacity = queueCapacity;
    settings.backgroundWorkerCount = backgroundWorkers;
    settings.backgroundQueueCapacity = backgroundQueueCapacity;
    return settings;
}

class Recorder {
   public:
    int calls = 0;
    uint32_t pendingSeen = 0;  // Counter value seen from inside the last job.
    ME::Jobs::JobCounter* counter = nullptr;
};

void RecordJob(void* context) {
    Recorder* recorder = static_cast<Recorder*>(context);
    ++recorder->calls;
    if (recorder->counter != nullptr) {
        recorder->pendingSeen = recorder->counter->pending.load();
    }
}

void AddOneJob(void* context) {
    ++*static_cast<int*>(context);
}

}  // namespace

TEST(JobSystem, InitWithZeroWorkers) {
    ME::Jobs::JobSystem jobs;
    EXPECT(jobs.Init(MakeSettings(0, 64)));
    EXPECT(jobs.GetWorkerCount() == 0);
    jobs.End();
}

TEST(JobSystem, InitAboveWorkerCapFails) {
    ME::Jobs::JobSystem jobs;
    EXPECT(!jobs.Init(MakeSettings(ME::Constants::MaxJobWorkerCount + 1, 64)));
}

TEST(JobSystem, InitTwiceFails) {
    ME::Jobs::JobSystem jobs;
    EXPECT(jobs.Init(MakeSettings(0, 64)));
    EXPECT(!jobs.Init(MakeSettings(0, 64)));
    jobs.End();
}

TEST(JobSystem, CanInitAgainAfterEnd) {
    ME::Jobs::JobSystem jobs;
    EXPECT(jobs.Init(MakeSettings(0, 64)));
    jobs.End();
    EXPECT(jobs.Init(MakeSettings(0, 64)));
    jobs.End();
}

TEST(JobSystem, SubmitBeforeInitFails) {
    ME::Jobs::JobSystem jobs;
    int value = 0;
    EXPECT(!jobs.Submit(&AddOneJob, &value, nullptr));
    EXPECT(value == 0);
}

TEST(JobSystem, SubmitNullJobFails) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(0, 64));
    ME::Jobs::JobCounter counter;

    EXPECT(!jobs.Submit(nullptr, nullptr, &counter));
    EXPECT(counter.pending.load() == 0);
    jobs.End();
}

TEST(JobSystem, JobRunsOnceWithItsContext) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(0, 64));
    Recorder recorder;

    EXPECT(jobs.Submit(&RecordJob, &recorder, nullptr));
    EXPECT(recorder.calls == 1);
    jobs.End();
}

TEST(JobSystem, CounterIsHeldWhileJobRuns) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(0, 64));
    ME::Jobs::JobCounter counter;
    Recorder recorder;
    recorder.counter = &counter;

    jobs.Submit(&RecordJob, &recorder, &counter);
    EXPECT(recorder.pendingSeen == 1);
    EXPECT(counter.pending.load() == 0);
    jobs.End();
}

TEST(JobSystem, ManyJobsAllRunAndWaitReturns) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(0, 64));
    ME::Jobs::JobCounter counter;
    int value = 0;

    for (int i = 0; i < 100; ++i) {
        EXPECT(jobs.Submit(&AddOneJob, &value, &counter));
    }
    jobs.Wait(counter);

    EXPECT(value == 100);
    EXPECT(counter.pending.load() == 0);
    jobs.End();
}

TEST(JobSystem, WaitOnUnusedCounterReturns) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(0, 64));
    ME::Jobs::JobCounter counter;

    jobs.Wait(counter);
    EXPECT(counter.pending.load() == 0);
    jobs.End();
}

namespace {

class MemberJobTarget {
   public:
    int calls = 0;

    void Run() {
        ++calls;
    }
};

}  // namespace

TEST(JobSystem, MakeJobRunsMemberOnItsObject) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(0, 64));
    ME::Jobs::JobCounter counter;
    MemberJobTarget first;
    MemberJobTarget second;

    EXPECT(jobs.Submit(ME::Jobs::MakeJob<MemberJobTarget, &MemberJobTarget::Run>(&second), &counter));
    jobs.Wait(counter);

    EXPECT(first.calls == 0);
    EXPECT(second.calls == 1);
    jobs.End();
}

TEST(JobSystem, EmptyJobFails) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(0, 64));

    EXPECT(!jobs.Submit(ME::Jobs::Job{}, nullptr));
    jobs.End();
}

namespace {

class DoneRecorder {
   public:
    ME::Jobs::JobCounter* counter = nullptr;
    bool doneSeenInside = true;  // IsDone() as seen from inside the job.
};

void RecordDoneJob(void* context) {
    DoneRecorder* recorder = static_cast<DoneRecorder*>(context);
    recorder->doneSeenInside = recorder->counter->IsDone();
}

// Fire-and-forget payload: the job deletes it and reports through a pointer that outlives it.
class OwnedPayload {
   public:
    int* deletedCount = nullptr;
};

void DeletePayloadJob(void* context) {
    OwnedPayload* payload = static_cast<OwnedPayload*>(context);
    ++*payload->deletedCount;
    delete payload;
}

}  // namespace

TEST(JobSystem, BackgroundJobRunsOnceWithItsContext) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(0, 64));
    ME::Jobs::JobCounter counter;
    Recorder recorder;
    recorder.counter = &counter;

    EXPECT(jobs.SubmitBackground(&RecordJob, &recorder, &counter));
    EXPECT(recorder.calls == 1);
    EXPECT(recorder.pendingSeen == 1);
    EXPECT(counter.pending.load() == 0);
    jobs.End();
}

TEST(JobSystem, IsDoneTracksBackgroundJob) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(0, 64));
    ME::Jobs::JobCounter counter;
    DoneRecorder recorder;
    recorder.counter = &counter;

    EXPECT(counter.IsDone());
    EXPECT(jobs.SubmitBackground(&RecordDoneJob, &recorder, &counter));
    EXPECT(!recorder.doneSeenInside);
    EXPECT(counter.IsDone());
    jobs.End();
}

TEST(JobSystem, FireAndForgetJobFreesItsContext) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(0, 64));
    int deletedCount = 0;
    OwnedPayload* payload = new OwnedPayload();
    payload->deletedCount = &deletedCount;

    EXPECT(jobs.SubmitBackground(&DeletePayloadJob, payload, nullptr));
    EXPECT(deletedCount == 1);
    jobs.End();
}

TEST(JobSystem, MakeJobRunsInBackground) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(0, 64));
    ME::Jobs::JobCounter counter;
    MemberJobTarget target;

    EXPECT(jobs.SubmitBackground(ME::Jobs::MakeJob<MemberJobTarget, &MemberJobTarget::Run>(&target), &counter));
    EXPECT(counter.IsDone());
    EXPECT(target.calls == 1);
    jobs.End();
}

TEST(JobSystem, BackgroundNullJobFails) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(0, 64));
    ME::Jobs::JobCounter counter;

    EXPECT(!jobs.SubmitBackground(nullptr, nullptr, &counter));
    EXPECT(!jobs.SubmitBackground(ME::Jobs::Job{}, &counter));
    EXPECT(counter.IsDone());
    jobs.End();
}

TEST(JobSystem, BackgroundBeforeInitFails) {
    ME::Jobs::JobSystem jobs;
    int value = 0;
    EXPECT(!jobs.SubmitBackground(&AddOneJob, &value, nullptr));
    EXPECT(value == 0);
}

// Worker mode (3 workers). On web Init falls back to 0 workers, so these run inline there and still pass.
namespace {

constexpr uint32_t kTestWorkers = 3;

void AddOneAtomicJob(void* context) {
    static_cast<std::atomic<int>*>(context)->fetch_add(1, std::memory_order_relaxed);
}

}  // namespace

TEST(JobSystem, InitWithWorkers) {
    ME::Jobs::JobSystem jobs;
    EXPECT(jobs.Init(MakeSettings(kTestWorkers, 64)));
#if defined(ME_WEB)
    EXPECT(jobs.GetWorkerCount() == 0);
#else
    EXPECT(jobs.GetWorkerCount() == kTestWorkers);
#endif
    jobs.End();
}

TEST(JobSystem, WorkersNeedAQueue) {
#if !defined(ME_WEB)
    ME::Jobs::JobSystem jobs;
    EXPECT(!jobs.Init(MakeSettings(kTestWorkers, 0)));
#endif
}

TEST(JobSystem, WorkersRunManyJobs) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(kTestWorkers, 64));
    ME::Jobs::JobCounter counter;
    std::atomic<int> total{0};

    for (int i = 0; i < 1'000; ++i) {
        EXPECT(jobs.Submit(&AddOneAtomicJob, &total, &counter));
    }
    jobs.Wait(counter);

    EXPECT(total.load() == 1'000);
    EXPECT(counter.IsDone());
    jobs.End();
}

TEST(JobSystem, FullQueueRunsJobsInline) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(kTestWorkers, 2));
    ME::Jobs::JobCounter counter;
    std::atomic<int> total{0};

    for (int i = 0; i < 100; ++i) {
        EXPECT(jobs.Submit(&AddOneAtomicJob, &total, &counter));
    }
    jobs.Wait(counter);

    EXPECT(total.load() == 100);
    jobs.End();
}

TEST(JobSystem, EndRunsQueuedJobs) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(kTestWorkers, 64));
    std::atomic<int> total{0};

    for (int i = 0; i < 50; ++i) {
        jobs.Submit(&AddOneAtomicJob, &total, nullptr);
    }
    jobs.End();

    EXPECT(total.load() == 50);
}

TEST(JobSystem, RepeatedWaitsWithWorkers) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(kTestWorkers, 64));
    std::atomic<int> total{0};

    for (int round = 0; round < 100; ++round) {
        ME::Jobs::JobCounter counter;
        for (int i = 0; i < 8; ++i) {
            jobs.Submit(&AddOneAtomicJob, &total, &counter);
        }
        jobs.Wait(counter);
        EXPECT(counter.IsDone());
    }

    EXPECT(total.load() == 800);
    jobs.End();
}

// The web build has no threads to call from.
#if !defined(ME_WEB)
TEST(JobSystem, OtherThreadIsRefused) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(kTestWorkers, 64));
    std::atomic<int> total{0};
    bool submitted = true;
    bool submittedBackground = true;

    std::thread other([&] {
        submitted = jobs.Submit(&AddOneAtomicJob, &total, nullptr);
        submittedBackground = jobs.SubmitBackground(&AddOneAtomicJob, &total, nullptr);
    });
    other.join();

    EXPECT(!submitted);
    EXPECT(!submittedBackground);
    EXPECT(total.load() == 0);
    jobs.End();
}
#endif

// Background threads (1 background worker). On web Init runs without threads, so jobs run inline there.
namespace {

void RecordThreadJob(void* context) {
    *static_cast<std::thread::id*>(context) = std::this_thread::get_id();
}

// Holds a background thread busy until the test releases it.
class Gate {
   public:
    std::atomic<bool> started{false};
    std::atomic<bool> released{false};
};

void GateJob(void* context) {
    Gate* gate = static_cast<Gate*>(context);
    gate->started.store(true);
    while (!gate->released.load()) {
        std::this_thread::yield();
    }
}

}  // namespace

TEST(JobSystem, BackgroundAboveCapFails) {
    ME::Jobs::JobSystem jobs;
    EXPECT(!jobs.Init(MakeSettings(0, 64, ME::Constants::MaxBackgroundJobWorkerCount + 1)));
}

TEST(JobSystem, FrameInlineWithBackgroundThread) {
    ME::Jobs::JobSystem jobs;
    EXPECT(jobs.Init(MakeSettings(0, 64, 1)));
    EXPECT(jobs.GetWorkerCount() == 0);
#if defined(ME_WEB)
    EXPECT(jobs.GetBackgroundWorkerCount() == 0);
#else
    EXPECT(jobs.GetBackgroundWorkerCount() == 1);
#endif
    int value = 0;
    EXPECT(jobs.Submit(&AddOneJob, &value, nullptr));
    EXPECT(value == 1);  // No frame workers: ran inline.
    jobs.End();
}

TEST(JobSystem, EndRunsQueuedBackgroundJobs) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(0, 64, 1, 64));
    std::atomic<int> total{0};

    for (int i = 0; i < 20; ++i) {
        EXPECT(jobs.SubmitBackground(&AddOneAtomicJob, &total, nullptr));
    }
    jobs.End();

    EXPECT(total.load() == 20);
}

TEST(JobSystem, FireAndForgetOnBackgroundThread) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(0, 64, 1));
    int deletedCount = 0;
    OwnedPayload* payload = new OwnedPayload();
    payload->deletedCount = &deletedCount;

    EXPECT(jobs.SubmitBackground(&DeletePayloadJob, payload, nullptr));
    jobs.End();  // Joins the thread, so its write is visible here.

    EXPECT(deletedCount == 1);
}

TEST(JobSystem, FrameAndBackgroundShareACounter) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(kTestWorkers, 64, 1, 64));
    ME::Jobs::JobCounter counter;
    std::atomic<int> total{0};

    for (int i = 0; i < 100; ++i) {
        jobs.Submit(&AddOneAtomicJob, &total, &counter);
    }
    for (int i = 0; i < 10; ++i) {
        EXPECT(jobs.SubmitBackground(&AddOneAtomicJob, &total, &counter));
    }
    jobs.Wait(counter);

    EXPECT(total.load() == 110);
    EXPECT(counter.IsDone());
    jobs.End();
}

// These need real threads, which the web build does not have.
#if !defined(ME_WEB)
TEST(JobSystem, BackgroundNeedsAQueue) {
    ME::Jobs::JobSystem jobs;
    EXPECT(!jobs.Init(MakeSettings(0, 64, 1, 0)));
}

TEST(JobSystem, BackgroundJobRunsOffTheCaller) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(kTestWorkers, 64, 1));
    ME::Jobs::JobCounter counter;
    std::thread::id ranOn;

    EXPECT(jobs.SubmitBackground(&RecordThreadJob, &ranOn, &counter));
    jobs.Wait(counter);  // Sleeps; Wait never runs a background job itself.

    EXPECT(counter.IsDone());
    EXPECT(ranOn != std::thread::id());
    EXPECT(ranOn != std::this_thread::get_id());
    jobs.End();
}

TEST(JobSystem, FullBackgroundQueueRefuses) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(MakeSettings(0, 64, 1, 1));
    ME::Jobs::JobCounter counter;
    Gate gate;
    std::atomic<int> total{0};

    // The gate job holds the only background thread; the next job fills the one queue slot.
    EXPECT(jobs.SubmitBackground(&GateJob, &gate, &counter));
    while (!gate.started.load()) {
        std::this_thread::yield();
    }
    EXPECT(jobs.SubmitBackground(&AddOneAtomicJob, &total, &counter));
    EXPECT(!jobs.SubmitBackground(&AddOneAtomicJob, &total, &counter));

    gate.released.store(true);
    jobs.Wait(counter);  // Returns, so the refused job was never counted.

    EXPECT(total.load() == 1);
    jobs.End();
}
#endif
