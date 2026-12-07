#pragma once

#include <string>
#include <vector>

namespace IW5::mw2
{
    // MW3 x64 fork: streamed sounds (snd_alias_t with a StreamedSound) are not stored in zones. Both MW2 and MW3
    // read them from sound/<dir>/<name> inside main/*.iwd (MW2: 249 .mp3 + 17946 .wav, MW3 Steam: 313 + 21179).
    // The sound converter records every MW2 streamed file it converts; after the zone is written, the Linker copies
    // the ones that are not in the MW3 iwds into "<zone>.iwd" next to the .ff.
    void AddMw3MainFolder(const std::string& folder);
    void AddMw2StreamedSoundFile(const std::string& path);
    void WriteMw2StreamedSounds(const std::string& outDir, const std::string& zoneName);

    // Folders registered with AddMw2MainFolder (LoaderMw2IW5.cpp)
    const std::vector<std::string>& GetMw2MainFolders();
} // namespace IW5::mw2
