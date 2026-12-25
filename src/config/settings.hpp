#pragma once

#include <filesystem>

namespace config {
    struct Settings {
        bool logging;
        bool skipIntro;
        unsigned workers;
        bool anisotropicFiltering;
        bool systemDetection;
        bool skipMapCheck;
        bool startupFix;
        bool smt;
        bool unclamp;
        bool sensitivity;
        bool terrain;
        bool resetOutposts;
        bool rewards;
        bool skipLooting;
        bool largeAddressAware;
    };

    Settings read(const std::filesystem::path &path);
} // namespace config
