/**
 * ParallelFor: splits an index range [0, count) into chunks and runs them as jobs on a JobSystem,
 * returning when every chunk is done. Results must not depend on the order chunks run in.
 * The caller runs one chunk itself; with 0 workers the whole range is one chunk, run inline.
 */

#pragma once

#include <cstdint>

#include "moksha/shared/jobs/job_system.h"

namespace ME::Jobs {

// Called once per chunk with the half-open index range [begin, end) it owns.
using RangeFn = void (*)(void* context, uint32_t begin, uint32_t end);

// A range function as one value. Fill it directly for a free function, or use MakeRangeJob for a member.
class RangeJob {
   public:
    RangeFn fn = nullptr;
    void* context = nullptr;
};

namespace Detail {
template <typename T, void (T::*Method)(uint32_t, uint32_t)>
void MemberRangeThunk(void* object, uint32_t begin, uint32_t end) {
    (static_cast<T*>(object)->*Method)(begin, end);
}
}  // namespace Detail

// A RangeJob that calls object->Method(begin, end); the thunk is generated at compile time.
// Usage: ParallelFor(jobs, count, 256, MakeRangeJob<GameMain, &GameMain::MoveParticles>(this)).
template <typename T, void (T::*Method)(uint32_t, uint32_t)>
RangeJob MakeRangeJob(T* object) {
    RangeJob job;
    job.fn = &Detail::MemberRangeThunk<T, Method>;
    job.context = object;
    return job;
}

// Calls fn over [0, count) in chunks of at least minChunk indices (0 counts as 1), at most one chunk per worker
// plus the caller. Every index runs exactly once, even if jobs can't be queued. False (and a log) if fn is null.
bool ParallelFor(JobSystem& jobs, uint32_t count, uint32_t minChunk, RangeFn fn, void* context);

// Same as ParallelFor(jobs, count, minChunk, job.fn, job.context); for range jobs made with MakeRangeJob.
inline bool ParallelFor(JobSystem& jobs, uint32_t count, uint32_t minChunk, const RangeJob& job) {
    return ParallelFor(jobs, count, minChunk, job.fn, job.context);
}

// How many chunks a range splits into: as many as keep minChunk indices each, capped at maxChunks; 0 for count 0.
uint32_t GetChunkCount(uint32_t count, uint32_t minChunk, uint32_t maxChunks);

// The range of chunk index (< chunkCount, chunkCount > 0): chunk sizes differ by at most 1, larger chunks first.
void GetChunkRange(uint32_t count, uint32_t chunkCount, uint32_t index, uint32_t& outBegin, uint32_t& outEnd);

}  // namespace ME::Jobs
