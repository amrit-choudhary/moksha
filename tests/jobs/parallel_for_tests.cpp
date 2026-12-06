/**
 * Tests for ParallelFor and its chunk math.
 */

#include <cstdint>

#include "moksha/shared/jobs/job_system.h"
#include "moksha/shared/jobs/parallel_for.h"
#include "moksha/test_framework/test_framework.h"

namespace {

constexpr uint32_t kMaxIndices = 1'000;

// Counts how often each index was visited, and how many chunks ran.
class VisitRecorder {
   public:
    uint8_t visits[kMaxIndices] = {};
    int chunkCalls = 0;
};

void RecordRange(void* context, uint32_t begin, uint32_t end) {
    VisitRecorder* recorder = static_cast<VisitRecorder*>(context);
    ++recorder->chunkCalls;
    for (uint32_t i = begin; i < end; ++i) {
        ++recorder->visits[i];
    }
}

bool EachVisitedOnce(const VisitRecorder& recorder, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        if (recorder.visits[i] != 1) {
            return false;
        }
    }
    return true;
}

// True if the chunks cover [0, count) in order with no gap or overlap, and differ in size by at most 1.
bool ChunksTileRange(uint32_t count, uint32_t chunkCount) {
    uint32_t expectedBegin = 0;
    uint32_t minSize = UINT32_MAX;
    uint32_t maxSize = 0;
    for (uint32_t i = 0; i < chunkCount; ++i) {
        uint32_t begin = 0;
        uint32_t end = 0;
        ME::Jobs::GetChunkRange(count, chunkCount, i, begin, end);
        if (begin != expectedBegin || end < begin) {
            return false;
        }
        const uint32_t size = end - begin;
        minSize = size < minSize ? size : minSize;
        maxSize = size > maxSize ? size : maxSize;
        expectedBegin = end;
    }
    return expectedBegin == count && maxSize - minSize <= 1;
}

}  // namespace

TEST(ParallelFor, ChunkCountZeroForEmptyRange) {
    EXPECT(ME::Jobs::GetChunkCount(0, 16, 8) == 0);
}

TEST(ParallelFor, ChunkCountOneWhenRangeSmallerThanMinChunk) {
    EXPECT(ME::Jobs::GetChunkCount(5, 16, 8) == 1);
}

TEST(ParallelFor, ChunkCountKeepsMinChunkSize) {
    EXPECT(ME::Jobs::GetChunkCount(100, 30, 8) == 3);  // 3 chunks of 33-34, never 4 of 25
}

TEST(ParallelFor, ChunkCountCappedByMaxChunks) {
    EXPECT(ME::Jobs::GetChunkCount(1'000, 1, 4) == 4);
}

TEST(ParallelFor, ChunkCountTreatsZeroLimitsAsOne) {
    EXPECT(ME::Jobs::GetChunkCount(10, 0, 100) == 10);
    EXPECT(ME::Jobs::GetChunkCount(10, 1, 0) == 1);
}

TEST(ParallelFor, ChunkRangesTileTheRange) {
    EXPECT(ChunksTileRange(1, 1));
    EXPECT(ChunksTileRange(10, 1));
    EXPECT(ChunksTileRange(10, 3));
    EXPECT(ChunksTileRange(10, 10));
    EXPECT(ChunksTileRange(1'000, 7));
}

TEST(ParallelFor, UnevenRangePutsLargerChunksFirst) {
    uint32_t begin = 0;
    uint32_t end = 0;
    ME::Jobs::GetChunkRange(10, 3, 0, begin, end);  // 10 in 3 chunks: 4, 3, 3
    EXPECT(begin == 0 && end == 4);
    ME::Jobs::GetChunkRange(10, 3, 1, begin, end);
    EXPECT(begin == 4 && end == 7);
    ME::Jobs::GetChunkRange(10, 3, 2, begin, end);
    EXPECT(begin == 7 && end == 10);
}

TEST(ParallelFor, VisitsEveryIndexOnce) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(0, 64);
    VisitRecorder recorder;

    EXPECT(ME::Jobs::ParallelFor(jobs, kMaxIndices, 16, &RecordRange, &recorder));
    EXPECT(EachVisitedOnce(recorder, kMaxIndices));
    EXPECT(recorder.chunkCalls == 1);  // 0 workers: one chunk, run by the caller
    jobs.End();
}

TEST(ParallelFor, EmptyRangeCallsNothing) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(0, 64);
    VisitRecorder recorder;

    EXPECT(ME::Jobs::ParallelFor(jobs, 0, 16, &RecordRange, &recorder));
    EXPECT(recorder.chunkCalls == 0);
    jobs.End();
}

TEST(ParallelFor, NullFnFails) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(0, 64);

    EXPECT(!ME::Jobs::ParallelFor(jobs, 10, 1, nullptr, nullptr));
    jobs.End();
}

TEST(ParallelFor, RunsEveryIndexWithoutInit) {
    ME::Jobs::JobSystem jobs;
    VisitRecorder recorder;

    EXPECT(ME::Jobs::ParallelFor(jobs, 100, 1, &RecordRange, &recorder));
    EXPECT(EachVisitedOnce(recorder, 100));
}

namespace {

class MemberRangeTarget {
   public:
    VisitRecorder recorder;

    void Visit(uint32_t begin, uint32_t end) {
        RecordRange(&recorder, begin, end);
    }
};

}  // namespace

TEST(ParallelFor, MakeRangeJobVisitsEveryIndexOnce) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(0, 64);
    MemberRangeTarget target;

    EXPECT(ME::Jobs::ParallelFor(jobs, kMaxIndices, 16,
                                 ME::Jobs::MakeRangeJob<MemberRangeTarget, &MemberRangeTarget::Visit>(&target)));
    EXPECT(EachVisitedOnce(target.recorder, kMaxIndices));
    jobs.End();
}

TEST(ParallelFor, EmptyRangeJobFails) {
    ME::Jobs::JobSystem jobs;
    jobs.Init(0, 64);

    EXPECT(!ME::Jobs::ParallelFor(jobs, 10, 1, ME::Jobs::RangeJob{}));
    jobs.End();
}
