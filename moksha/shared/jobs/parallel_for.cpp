#include "moksha/shared/jobs/parallel_for.h"

#include "moksha/logging/logging.h"
#include "moksha/shared/misc/engine_limits.h"

namespace ME::Jobs {

namespace {

// One chunk of a ParallelFor, submitted as a job. Lives on the caller's stack until Wait returns.
class ChunkJob {
   public:
    RangeFn fn = nullptr;
    void* context = nullptr;
    uint32_t begin = 0;
    uint32_t end = 0;
};

void RunChunkJob(void* job) {
    const ChunkJob* chunkJob = static_cast<const ChunkJob*>(job);
    chunkJob->fn(chunkJob->context, chunkJob->begin, chunkJob->end);
}

}  // namespace

bool ParallelFor(JobSystem& jobs, uint32_t count, uint32_t minChunk, RangeFn fn, void* context) {
    if (fn == nullptr) {
        LogError("ParallelFor: fn is null.");
        return false;
    }
    if (count == 0) {
        return true;
    }

    uint32_t maxChunks = jobs.GetWorkerCount() + 1;
    if (maxChunks > Constants::MaxParallelForChunkCount) {
        maxChunks = Constants::MaxParallelForChunkCount;
    }
    const uint32_t chunkCount = GetChunkCount(count, minChunk, maxChunks);

    ChunkJob chunkJobs[Constants::MaxParallelForChunkCount];
    JobCounter counter;

    // Chunks 1..N-1 go to the job system; a chunk it refuses runs here instead.
    for (uint32_t i = 1; i < chunkCount; ++i) {
        ChunkJob& job = chunkJobs[i];
        job.fn = fn;
        job.context = context;
        GetChunkRange(count, chunkCount, i, job.begin, job.end);
        if (!jobs.Submit(&RunChunkJob, &job, &counter)) {
            RunChunkJob(&job);
        }
    }

    // The caller runs chunk 0 itself, then waits for the rest.
    uint32_t begin = 0;
    uint32_t end = 0;
    GetChunkRange(count, chunkCount, 0, begin, end);
    fn(context, begin, end);

    jobs.Wait(counter);
    return true;
}

uint32_t GetChunkCount(uint32_t count, uint32_t minChunk, uint32_t maxChunks) {
    if (count == 0) {
        return 0;
    }
    if (minChunk == 0) {
        minChunk = 1;
    }
    if (maxChunks == 0) {
        maxChunks = 1;
    }

    // Rounded down, so no chunk is smaller than minChunk.
    uint32_t chunkCount = count / minChunk;
    if (chunkCount == 0) {
        chunkCount = 1;
    }
    return chunkCount < maxChunks ? chunkCount : maxChunks;
}

void GetChunkRange(uint32_t count, uint32_t chunkCount, uint32_t index, uint32_t& outBegin, uint32_t& outEnd) {
    const uint32_t baseSize = count / chunkCount;
    const uint32_t remainder = count % chunkCount;

    // The first `remainder` chunks get one extra index.
    outBegin = index * baseSize + (index < remainder ? index : remainder);
    outEnd = outBegin + baseSize + (index < remainder ? 1 : 0);
}

}  // namespace ME::Jobs
