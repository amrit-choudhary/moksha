/**
 * Tests for JobSystem in inline mode (0 workers).
 */

#include <cstdint>

#include "moksha/shared/jobs/job_system.h"
#include "moksha/test_framework/test_framework.h"

namespace {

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
    EXPECT(jobs.Init(0, 64));
    EXPECT(jobs.GetWorkerCount() == 0);
    jobs.End();
}

TEST(JobSystem, InitRejectsWorkersForNow) {
    ME::Jobs::JobSystem jobs;
    EXPECT(!jobs.Init(4, 64));
}

TEST(JobSystem, InitTwiceFails) {
    ME::Jobs::JobSystem jobs;
    EXPECT(jobs.Init(0, 64));
    EXPECT(!jobs.Init(0, 64));
    jobs.End();
}

TEST(JobSystem, CanInitAgainAfterEnd) {
    ME::Jobs::JobSystem jobs;
    EXPECT(jobs.Init(0, 64));
    jobs.End();
    EXPECT(jobs.Init(0, 64));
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
    jobs.Init(0, 64);
    ME::Jobs::JobCounter counter;

    EXPECT(!jobs.Submit(nullptr, nullptr, &counter));
    EXPECT(counter.pending.load() == 0);
    jobs.End();
}

TEST(JobSystem, JobRunsOnceWithItsContext) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(0, 64);
    Recorder recorder;

    EXPECT(jobs.Submit(&RecordJob, &recorder, nullptr));
    EXPECT(recorder.calls == 1);
    jobs.End();
}

TEST(JobSystem, CounterIsHeldWhileJobRuns) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(0, 64);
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
    jobs.Init(0, 64);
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
    jobs.Init(0, 64);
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
    jobs.Init(0, 64);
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
    jobs.Init(0, 64);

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
    jobs.Init(0, 64);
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
    jobs.Init(0, 64);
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
    jobs.Init(0, 64);
    int deletedCount = 0;
    OwnedPayload* payload = new OwnedPayload();
    payload->deletedCount = &deletedCount;

    EXPECT(jobs.SubmitBackground(&DeletePayloadJob, payload, nullptr));
    EXPECT(deletedCount == 1);
    jobs.End();
}

TEST(JobSystem, MakeJobRunsInBackground) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(0, 64);
    ME::Jobs::JobCounter counter;
    MemberJobTarget target;

    EXPECT(jobs.SubmitBackground(ME::Jobs::MakeJob<MemberJobTarget, &MemberJobTarget::Run>(&target), &counter));
    EXPECT(counter.IsDone());
    EXPECT(target.calls == 1);
    jobs.End();
}

TEST(JobSystem, BackgroundNullJobFails) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(0, 64);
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
