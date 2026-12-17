/**
 * Job system settings from config: worker counts as games and settings.ini give them ("auto" or a number), turned
 * into JobSystemSettings. Shared by the client and server apps, so both parse and resolve counts the same way.
 */

#pragma once

#include <cstdint>
#include <string>

#include "moksha/shared/jobs/job_system.h"

namespace ME::Jobs {

// A frame worker count meaning "pick from the core count" (GetAutoWorkerCount).
constexpr int32_t AutoWorkerCount = -1;

// Frame workers for "auto": cores - 1 (one is left for the main thread), at most MaxAutoJobWorkerCount, and at most
// MaxAutoMobileJobWorkerCount on iOS and Android. 0 on web or when the core count is unknown.
uint32_t GetAutoWorkerCount();

// Parses a frame worker count: "auto" or "-1" (AutoWorkerCount), or 0..MaxJobWorkerCount.
// False (outCount unchanged) for anything else.
bool ParseJobWorkerCount(const std::string& text, int32_t& outCount);

// Parses a background worker count: 0..MaxBackgroundJobWorkerCount. False (outCount unchanged) for anything else.
bool ParseBackgroundJobWorkerCount(const std::string& text, uint32_t& outCount);

// Settings with workers (any negative = auto) and backgroundWorkers, and the default queue capacities.
// Counts above their cap are lowered to it, with a warning. On web both counts are 0 (no threads), without a warning.
JobSystemSettings MakeJobSystemSettings(int32_t workers, uint32_t backgroundWorkers);

}  // namespace ME::Jobs
