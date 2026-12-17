#include "moksha/shared/jobs/job_config.h"

#include <cstdlib>
#include <thread>

#include "moksha/logging/logging.h"
#include "moksha/shared/misc/engine_limits.h"

namespace ME::Jobs {

namespace {

// Parses a whole decimal integer in [minValue, maxValue]. False for junk, trailing text or out of range.
bool ParseIntInRange(const std::string& text, long minValue, long maxValue, long& outValue) {
    char* end = nullptr;
    const long value = std::strtol(text.c_str(), &end, 10);
    if (end == text.c_str() || *end != '\0' || value < minValue || value > maxValue) {
        return false;
    }
    outValue = value;
    return true;
}

}  // namespace

uint32_t GetAutoWorkerCount() {
#if defined(ME_WEB)
    return 0;
#else
    const uint32_t cores = std::thread::hardware_concurrency();  // 0 = unknown
    uint32_t count = cores > 1 ? cores - 1 : 0;
    if (count > Constants::MaxAutoJobWorkerCount) {
        count = Constants::MaxAutoJobWorkerCount;
    }
#if defined(ME_IOS) || defined(ME_ANDROID)
    // Phones mix fast and slow cores and throttle with heat; stay on the fast ones.
    if (count > Constants::MaxAutoMobileJobWorkerCount) {
        count = Constants::MaxAutoMobileJobWorkerCount;
    }
#endif
    return count;
#endif
}

bool ParseJobWorkerCount(const std::string& text, int32_t& outCount) {
    if (text == "auto") {
        outCount = AutoWorkerCount;
        return true;
    }
    long value = 0;
    if (!ParseIntInRange(text, AutoWorkerCount, Constants::MaxJobWorkerCount, value)) {
        return false;
    }
    outCount = static_cast<int32_t>(value);
    return true;
}

bool ParseBackgroundJobWorkerCount(const std::string& text, uint32_t& outCount) {
    long value = 0;
    if (!ParseIntInRange(text, 0, Constants::MaxBackgroundJobWorkerCount, value)) {
        return false;
    }
    outCount = static_cast<uint32_t>(value);
    return true;
}

JobSystemSettings MakeJobSystemSettings(int32_t workers, uint32_t backgroundWorkers) {
    JobSystemSettings settings;

#if defined(ME_WEB)
    // No threads on web: both counts are 0, quietly, so default config doesn't warn on every start.
    (void)workers;
    (void)backgroundWorkers;
#else

    settings.workerCount = workers < 0 ? GetAutoWorkerCount() : static_cast<uint32_t>(workers);
    if (settings.workerCount > Constants::MaxJobWorkerCount) {
        LogWarning("Jobs: ", settings.workerCount, " workers requested; using ", Constants::MaxJobWorkerCount, ".");
        settings.workerCount = Constants::MaxJobWorkerCount;
    }

    settings.backgroundWorkerCount = backgroundWorkers;
    if (settings.backgroundWorkerCount > Constants::MaxBackgroundJobWorkerCount) {
        LogWarning("Jobs: ", settings.backgroundWorkerCount, " background workers requested; using ",
                   Constants::MaxBackgroundJobWorkerCount, ".");
        settings.backgroundWorkerCount = Constants::MaxBackgroundJobWorkerCount;
    }
#endif
    return settings;
}

}  // namespace ME::Jobs
