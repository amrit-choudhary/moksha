#include "moksha/shared/jobs/job_system.h"

#include "moksha/logging/logging.h"

namespace ME::Jobs {

JobSystem::~JobSystem() {
    // Threads left running would end the program when their std::thread is destroyed.
    End();
}

bool JobSystem::Init(const JobSystemSettings& settings) {
    if (isInitialized) {
        LogError("JobSystem: Init called twice.");
        return false;
    }

    uint32_t frameCount = settings.workerCount;
    uint32_t backgroundCount = settings.backgroundWorkerCount;
    if (frameCount > Constants::MaxJobWorkerCount) {
        LogError("JobSystem: ", frameCount, " workers requested, at most ", Constants::MaxJobWorkerCount, ".");
        return false;
    }
    if (backgroundCount > Constants::MaxBackgroundJobWorkerCount) {
        LogError("JobSystem: ", backgroundCount, " background workers requested, at most ",
                 Constants::MaxBackgroundJobWorkerCount, ".");
        return false;
    }
#if defined(ME_WEB)
    if (frameCount > 0 || backgroundCount > 0) {
        LogWarning("JobSystem: no threads on web; running every job inline.");
        frameCount = 0;
        backgroundCount = 0;
    }
#endif
    if (frameCount > 0 && settings.queueCapacity == 0) {
        LogError("JobSystem: workers need a queue capacity above 0.");
        return false;
    }
    if (backgroundCount > 0 && settings.backgroundQueueCapacity == 0) {
        LogError("JobSystem: background workers need a background queue capacity above 0.");
        return false;
    }

    ownerThread = std::this_thread::get_id();
    workerCount = frameCount;
    backgroundWorkerCount = backgroundCount;
    isStopping = false;

    if (frameCount > 0) {
        frameQueue.Allocate(settings.queueCapacity);
        for (uint32_t i = 0; i < frameCount; ++i) {
            workers[i] = std::thread(&JobSystem::WorkerLoop, this, &frameQueue, &frameWorkQueued);
        }
    }
    if (backgroundCount > 0) {
        backgroundQueue.Allocate(settings.backgroundQueueCapacity);
        for (uint32_t i = 0; i < backgroundCount; ++i) {
            backgroundWorkers[i] = std::thread(&JobSystem::WorkerLoop, this, &backgroundQueue, &backgroundWorkQueued);
        }
    }

    isInitialized = true;
    return true;
}

void JobSystem::End() {
    if (!isInitialized) {
        return;
    }
    if (!IsOwnerThread()) {
        LogError("JobSystem: End called from a thread that does not own the job system.");
        return;
    }

    if (HasThreads()) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            isStopping = true;
        }
        // Each pool empties its queue before its threads exit, so every submitted job still runs.
        frameWorkQueued.notify_all();
        backgroundWorkQueued.notify_all();
        for (uint32_t i = 0; i < workerCount; ++i) {
            workers[i].join();
        }
        for (uint32_t i = 0; i < backgroundWorkerCount; ++i) {
            backgroundWorkers[i].join();
        }
        frameQueue.Free();
        backgroundQueue.Free();
        isStopping = false;
    }

    isInitialized = false;
    workerCount = 0;
    backgroundWorkerCount = 0;
}

bool JobSystem::Submit(JobFn fn, void* context, JobCounter* counter) {
    if (!CheckSubmit("Submit", fn)) {
        return false;
    }

    QueuedJob job;
    job.fn = fn;
    job.context = context;
    job.counter = counter;

    if (counter != nullptr) {
        counter->pending.fetch_add(1, std::memory_order_relaxed);
    }

    if (workerCount > 0) {
        bool isQueued = false;
        {
            std::lock_guard<std::mutex> lock(mutex);
            isQueued = frameQueue.Push(job);
        }
        if (isQueued) {
            frameWorkQueued.notify_one();
            return true;
        }
    }

    // 0 workers or a full queue: the job runs now, on the caller.
    RunJob(job);
    return true;
}

bool JobSystem::SubmitBackground(JobFn fn, void* context, JobCounter* counter) {
    if (!CheckSubmit("SubmitBackground", fn)) {
        return false;
    }

    QueuedJob job;
    job.fn = fn;
    job.context = context;
    job.counter = counter;

    if (backgroundWorkerCount == 0) {
        // No background threads (always on web): the job runs now, on the caller.
        if (counter != nullptr) {
            counter->pending.fetch_add(1, std::memory_order_relaxed);
        }
        RunJob(job);
        return true;
    }

    bool isQueued = false;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (backgroundQueue.count < backgroundQueue.capacity) {
            // Counted only once it is sure to run; no thread can take it before the lock is released.
            if (counter != nullptr) {
                counter->pending.fetch_add(1, std::memory_order_relaxed);
            }
            isQueued = backgroundQueue.Push(job);
        }
    }
    if (!isQueued) {
        // A long job must not run inline; the caller keeps the context and can retry later.
        LogWarning("JobSystem: background queue is full; job refused.");
        return false;
    }
    backgroundWorkQueued.notify_one();
    return true;
}

void JobSystem::Wait(JobCounter& counter) {
    if (isInitialized && !IsOwnerThread()) {
        LogError("JobSystem: Wait called from a thread that does not own the job system (jobs cannot nest).");
        return;
    }

    if (!HasThreads()) {
        // Inline mode: Submit has already run every job, so the counter is 0 here.
        if (!counter.IsDone()) {
            LogError("JobSystem: Wait on a counter that no submitted job will bring to 0.");
        }
        return;
    }

    // Help with queued frame jobs (never background ones); sleep when the rest are already running on threads.
    std::unique_lock<std::mutex> lock(mutex);
    while (!counter.IsDone()) {
        if (frameQueue.count > 0) {
            const QueuedJob job = frameQueue.Pop();
            lock.unlock();
            RunJob(job);
            lock.lock();
        } else {
            jobFinished.wait(lock);
        }
    }
}

uint32_t JobSystem::GetWorkerCount() const {
    return workerCount;
}

uint32_t JobSystem::GetBackgroundWorkerCount() const {
    return backgroundWorkerCount;
}

void JobSystem::JobQueue::Allocate(uint32_t inCapacity) {
    slots = new QueuedJob[inCapacity];
    capacity = inCapacity;
    head = 0;
    count = 0;
}

void JobSystem::JobQueue::Free() {
    delete[] slots;
    slots = nullptr;
    capacity = 0;
    head = 0;
    count = 0;
}

bool JobSystem::JobQueue::Push(const QueuedJob& job) {
    if (count >= capacity) {
        return false;
    }
    slots[(head + count) % capacity] = job;
    ++count;
    return true;
}

JobSystem::QueuedJob JobSystem::JobQueue::Pop() {
    const QueuedJob job = slots[head];
    head = (head + 1) % capacity;
    --count;
    return job;
}

bool JobSystem::CheckSubmit(const char* name, JobFn fn) const {
    if (!isInitialized) {
        LogError("JobSystem: ", name, " called before Init.");
        return false;
    }
    if (!IsOwnerThread()) {
        LogError("JobSystem: ", name, " called from a thread that does not own the job system (jobs cannot nest).");
        return false;
    }
    if (fn == nullptr) {
        LogError("JobSystem: ", name, " got a null job.");
        return false;
    }
    return true;
}

bool JobSystem::IsOwnerThread() const {
    return std::this_thread::get_id() == ownerThread;
}

bool JobSystem::HasThreads() const {
    return workerCount > 0 || backgroundWorkerCount > 0;
}

void JobSystem::RunJob(const QueuedJob& job) {
    job.fn(job.context);

    // The counter may be destroyed as soon as it reaches 0, so it is not touched after the decrement.
    if (job.counter != nullptr && job.counter->pending.fetch_sub(1, std::memory_order_release) == 1 && HasThreads()) {
        // Notify under the lock, so a Wait between its check and its sleep cannot miss it.
        std::lock_guard<std::mutex> lock(mutex);
        jobFinished.notify_all();
    }
}

void JobSystem::WorkerLoop(JobQueue* queue, std::condition_variable* workQueued) {
    std::unique_lock<std::mutex> lock(mutex);
    while (true) {
        workQueued->wait(lock, [this, queue] { return queue->count > 0 || isStopping; });
        if (queue->count == 0) {
            return;  // Stopping, and nothing is left to run.
        }
        const QueuedJob job = queue->Pop();
        lock.unlock();
        RunJob(job);
        lock.lock();
    }
}

}  // namespace ME::Jobs
