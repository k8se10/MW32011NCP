#include "StepWriteTimestamp.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>

StepWriteTimestamp::StepWriteTimestamp() {}

void StepWriteTimestamp::PerformStep(ZoneWriter* zoneWriter, IWritingStream* stream)
{
    // time_t is not guaranteed to be 64bit so cast is necessary
    auto time = static_cast<int64_t>(std::time(nullptr));
    if (const auto* fixed = std::getenv("SOURCE_DATE_EPOCH")) // the same input, the same file: https://reproducible-builds.org/specs/source-date-epoch
        time = std::strtoll(fixed, nullptr, 10);
    stream->Write(&time, sizeof(time));
}
