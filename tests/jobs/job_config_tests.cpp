/**
 * Tests for job worker counts from config: auto, parsing, and turning counts into JobSystemSettings.
 */

#include <cstdint>

#include "moksha/shared/jobs/job_config.h"
#include "moksha/shared/misc/engine_limits.h"
#include "moksha/test_framework/test_framework.h"

TEST(JobConfig, AutoWorkerCountIsWithinCap) {
    const uint32_t count = ME::Jobs::GetAutoWorkerCount();
    EXPECT(count <= ME::Constants::MaxAutoJobWorkerCount);
#if defined(ME_WEB)
    EXPECT(count == 0);
#endif
}

TEST(JobConfig, ParsesAutoAndCounts) {
    int32_t count = 5;
    EXPECT(ME::Jobs::ParseJobWorkerCount("auto", count));
    EXPECT(count == ME::Jobs::AutoWorkerCount);

    count = 5;
    EXPECT(ME::Jobs::ParseJobWorkerCount("-1", count));
    EXPECT(count == ME::Jobs::AutoWorkerCount);

    EXPECT(ME::Jobs::ParseJobWorkerCount("0", count));
    EXPECT(count == 0);

    EXPECT(ME::Jobs::ParseJobWorkerCount("16", count));
    EXPECT(count == static_cast<int32_t>(ME::Constants::MaxJobWorkerCount));
}

TEST(JobConfig, RejectsBadWorkerCounts) {
    int32_t count = 3;
    EXPECT(!ME::Jobs::ParseJobWorkerCount("17", count));
    EXPECT(!ME::Jobs::ParseJobWorkerCount("-2", count));
    EXPECT(!ME::Jobs::ParseJobWorkerCount("", count));
    EXPECT(!ME::Jobs::ParseJobWorkerCount("four", count));
    EXPECT(!ME::Jobs::ParseJobWorkerCount("4x", count));
    EXPECT(!ME::Jobs::ParseJobWorkerCount("Auto", count));
    EXPECT(count == 3);
}

TEST(JobConfig, ParsesBackgroundCounts) {
    uint32_t count = 9;
    EXPECT(ME::Jobs::ParseBackgroundJobWorkerCount("0", count));
    EXPECT(count == 0);
    EXPECT(ME::Jobs::ParseBackgroundJobWorkerCount("4", count));
    EXPECT(count == ME::Constants::MaxBackgroundJobWorkerCount);

    EXPECT(!ME::Jobs::ParseBackgroundJobWorkerCount("5", count));
    EXPECT(!ME::Jobs::ParseBackgroundJobWorkerCount("-1", count));
    EXPECT(!ME::Jobs::ParseBackgroundJobWorkerCount("auto", count));
    EXPECT(count == ME::Constants::MaxBackgroundJobWorkerCount);
}

// The web build has no threads: settings always come out with 0 and 0.
#if defined(ME_WEB)
TEST(JobConfig, SettingsHaveNoThreadsOnWeb) {
    const ME::Jobs::JobSystemSettings settings = ME::Jobs::MakeJobSystemSettings(ME::Jobs::AutoWorkerCount, 1);
    EXPECT(settings.workerCount == 0);
    EXPECT(settings.backgroundWorkerCount == 0);
    EXPECT(settings.queueCapacity == ME::Constants::MaxQueuedJobCount);
}
#else
TEST(JobConfig, SettingsResolveAuto) {
    const ME::Jobs::JobSystemSettings settings = ME::Jobs::MakeJobSystemSettings(ME::Jobs::AutoWorkerCount, 1);
    EXPECT(settings.workerCount == ME::Jobs::GetAutoWorkerCount());
    EXPECT(settings.backgroundWorkerCount == 1);
    EXPECT(settings.queueCapacity == ME::Constants::MaxQueuedJobCount);
    EXPECT(settings.backgroundQueueCapacity == ME::Constants::MaxQueuedBackgroundJobCount);
}

TEST(JobConfig, SettingsKeepExplicitCounts) {
    const ME::Jobs::JobSystemSettings settings = ME::Jobs::MakeJobSystemSettings(3, 0);
    EXPECT(settings.workerCount == 3);
    EXPECT(settings.backgroundWorkerCount == 0);
}

TEST(JobConfig, SettingsClampToCaps) {
    const ME::Jobs::JobSystemSettings settings = ME::Jobs::MakeJobSystemSettings(100, 100);
    EXPECT(settings.workerCount == ME::Constants::MaxJobWorkerCount);
    EXPECT(settings.backgroundWorkerCount == ME::Constants::MaxBackgroundJobWorkerCount);
}

#endif

TEST(JobConfig, SettingsStartAJobSystem) {
    ME::Jobs::JobSystem jobs;
    EXPECT(jobs.Init(ME::Jobs::MakeJobSystemSettings(2, 1)));
    jobs.End();
}
