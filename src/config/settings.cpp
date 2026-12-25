#include "config/settings.hpp"

#include <charconv>
#include <cstring>

#include <mini/ini.h>

config::Settings config::read(const std::filesystem::path &path) {
    mINI::INIStructure ini;
    mINI::INIFile(path).read(ini);
    const auto enabled = [&](const char *section, bool fallback = true) {
        const auto value = ini.get(section).get("Enabled");
        if (value.empty())
            return fallback;
        return !_stricmp(value.c_str(), "true") ||
               !_stricmp(value.c_str(), "yes") || value == "1";
    };
    unsigned   workers = 0;
    const auto jobs    = ini.get("Job Threads");
    if (enabled("Job Threads", false)) {
        const auto value  = jobs.get("Workers");
        const auto end    = value.data() + value.size();
        const auto parsed = std::from_chars(value.data(), end, workers);
        if (parsed.ec != std::errc {} || parsed.ptr != end || workers < 4 || workers > 16)
            workers = 0;
    }
    return {enabled("Logging"), enabled("Intro Skip"), workers, enabled("Anisotropic Filtering"),
            enabled("System Detection", false), enabled("Skip Map Online Check"),
            enabled("CPU Startup Fix"), enabled("SMT Fix"), enabled("Disable Input Clamp"),
            enabled("Mouse Sensitivity", false), enabled("Terrain Lighting", false),
            enabled("Reset Outposts Anytime", false), enabled("Ubisoft Connect Rewards"),
            enabled("Skip Looting Animation", false), enabled("Large Address Aware", false)};
}
