#include "StepWriteZoneSizes.h"

#include <cstdint>

StepWriteZoneSizes::StepWriteZoneSizes(StepWriteZoneContentToMemory* memory)
    : m_memory(memory)
{
}

void StepWriteZoneSizes::PerformStep(ZoneWriter* zoneWriter, IWritingStream* stream)
{
    // XFile.size / externalSize are 32-bit in the zone (also for MW3 x64); size_t would write 8 bytes on an x64 host
    auto totalSize = static_cast<uint32_t>(m_memory->GetData()->m_total_size);
    uint32_t externalSize = 0;

    stream->Write(&totalSize, sizeof(totalSize));
    stream->Write(&externalSize, sizeof(externalSize));
}
