#pragma once
// Streaming Zstandard (.zst / .tar.zst) compression backed by bundled libzstd.
#include <windows.h>

#include <cstdint>

#include "lycan/compress.h"

namespace lycan {

struct ZstdOptions {
    int level = 3;                // native libzstd level (1..19)
    unsigned threads = 0;         // 0 = auto (multi-threaded for >= 2 MB inputs)
    uint64_t pledgedSize = 0;     // 0 = unknown
    ProgressFn progress;          // false cancels
};

// Maps LycanZip profile + generic 0..9 level to native libzstd compression level (1..19).
int ZstdLevelFor(Profile profile, int level);

// Compresses everything from `inHandle` (current file pointer to EOF) into `outHandle` as one Zstandard frame.
// Throws lycan::Error on cancel, disk full, read/write failure, or codec error.
void CompressHandleToZstd(HANDLE inHandle, HANDLE outHandle, const ZstdOptions& options = {});

}  // namespace lycan
