/**
 * Job system: runs small tasks (function pointer + context) and tracks them with counters.
 * Frame jobs go to frame workers, long background jobs to their own threads; each pool has a fixed queue. Without
 * threads (always on web) every job runs inline, so nothing requires them. Only the thread that called Init may use it.
 */

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

#include "moksha/shared/misc/engine_limits.h"

namespace ME::Jobs {

// A job: a plain function called with the context it was submitted with.
using JobFn = void (*)(void* context);

// A job as one value: fn is called with context. Fill it directly for a free function, or use MakeJob for a member.
class Job {
   public:
    JobFn fn = nullptr;
    void* context = nullptr;
};

namespace Detail {
template <typename T, void (T::*Method)()>
void MemberJobThunk(void* object) {
    (static_cast<T*>(object)->*Method)();
}
}  // namespace Detail

// A Job that calls object->Method(); the thunk is generated at compile time. object must outlive the job.
// Usage: jobs.Submit(MakeJob<GameMain, &GameMain::BuildPaths>(this), &counter).
template <typename T, void (T::*Method)()>
Job MakeJob(T* object) {
    Job job;
    job.fn = &Detail::MemberJobThunk<T, Method>;
    job.context = object;
    return job;
}

// Counts submitted jobs that have not finished; 0 = all done. Must outlive every job submitted with it.
class JobCounter {
   public:
    std::atomic<uint32_t> pending{0};

    // True once every job submitted with this counter has finished. Never waits; poll it each frame.
    bool IsDone() const {
        return pending.load(std::memory_order_acquire) == 0;
    }
};

// Threads and queue sizes for a JobSystem. Default = no threads: every job runs inline (safe everywhere).
class JobSystemSettings {
   public:
    uint32_t workerCount = 0;            // frame-job threads, at most MaxJobWorkerCount
    uint32_t backgroundWorkerCount = 0;  // background-job threads, at most MaxBackgroundJobWorkerCount
    uint32_t queueCapacity = Constants::MaxQueuedJobCount;                      // frame jobs waiting at once
    uint32_t backgroundQueueCapacity = Constants::MaxQueuedBackgroundJobCount;  // background jobs waiting at once
};

class JobSystem {
   public:
    JobSystem() = default;
    ~JobSystem();
    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    // Starts the frame and background threads. A pool with threads needs a queue capacity above 0. Web always runs
    // without threads. The calling thread becomes the owner. Returns false on bad settings or if already initialized.
    bool Init(const JobSystemSettings& settings);

    // Runs every queued job (background too), then stops and joins all threads. Owner thread only.
    void End();

    // Queues fn(context) for a frame worker; runs it inline with 0 workers or a full queue. counter (may be null)
    // counts it until it finishes. Returns false (nothing runs) if fn is null, not initialized, or not the owner.
    bool Submit(JobFn fn, void* context, JobCounter* counter);

    // Same as Submit(job.fn, job.context, counter); for jobs made with MakeJob.
    bool Submit(const Job& job, JobCounter* counter) {
        return Submit(job.fn, job.context, counter);
    }

    // Queues fn(context) for a background thread: long work that may span frames; poll counter->IsDone(). With 0
    // background workers it runs inline. Null counter = fire and forget: the job frees its own context. Returns false
    // (nothing runs, caller keeps ownership of context) on Submit's errors or when the background queue is full.
    bool SubmitBackground(JobFn fn, void* context, JobCounter* counter);

    // Same as SubmitBackground(job.fn, job.context, counter); for jobs made with MakeJob.
    bool SubmitBackground(const Job& job, JobCounter* counter) {
        return SubmitBackground(job.fn, job.context, counter);
    }

    // Returns once counter reaches 0. The caller runs queued frame jobs while waiting (never background jobs) and
    // sleeps only when none are left. Owner thread only.
    void Wait(JobCounter& counter);

    // Number of frame worker threads, not counting the caller.
    uint32_t GetWorkerCount() const;

    // Number of background threads.
    uint32_t GetBackgroundWorkerCount() const;

   private:
    class QueuedJob {
       public:
        JobFn fn = nullptr;
        void* context = nullptr;
        JobCounter* counter = nullptr;
    };

    // Fixed ring of queued jobs, allocated in Init. Every call needs the JobSystem mutex held.
    class JobQueue {
       public:
        void Allocate(uint32_t capacity);
        void Free();
        bool Push(const QueuedJob& job);  // false = full
        QueuedJob Pop();                  // count must be > 0

        QueuedJob* slots = nullptr;
        uint32_t capacity = 0;
        uint32_t head = 0;
        uint32_t count = 0;
    };

    bool CheckSubmit(const char* name, JobFn fn) const;
    bool IsOwnerThread() const;
    bool HasThreads() const;
    void RunJob(const QueuedJob& job);
    void WorkerLoop(JobQueue* queue, std::condition_variable* workQueued);

    bool isInitialized = false;
    uint32_t workerCount = 0;
    uint32_t backgroundWorkerCount = 0;
    std::thread::id ownerThread;
    std::thread workers[Constants::MaxJobWorkerCount];
    std::thread backgroundWorkers[Constants::MaxBackgroundJobWorkerCount];

    // Guarded by mutex. Each pool sleeps on its own "work queued"; jobFinished wakes Wait when a counter reaches 0.
    std::mutex mutex;
    std::condition_variable frameWorkQueued;
    std::condition_variable backgroundWorkQueued;
    std::condition_variable jobFinished;
    JobQueue frameQueue;
    JobQueue backgroundQueue;
    bool isStopping = false;
};

}  // namespace ME::Jobs
