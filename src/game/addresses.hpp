#pragma once

#include <Windows.h>

namespace game {
    struct Addresses {
        BYTE *probe, *worker, *reset, *affinityImport;
        BYTE *detectorCall, *detectorName, *loaderImport, *users;
        BYTE *clamp, *save, *load, *scale, *minimum, *inverse;
        BYTE *outposts, *lookup;
        BYTE *syncCall, *decode, *asyncCall, *enqueue;
        BYTE *mapCall, *helper;
    };

    // Resolve once before any engine patch. Missing or ambiguous sites stay null.
    const Addresses &addresses();
} // namespace game
