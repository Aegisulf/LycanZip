#include "lycan/zstd_stream.h"

#include <zstd.h>

#include <algorithm>
#include <thread>
#include <vector>

#include "lycan/error.h"
#include "lycan/testhooks.h"

namespace lycan {
namespace {

struct CCtxGuard {
    ZSTD_CCtx* ctx = ZSTD_createCCtx();
    ~CCtxGuard() { if (ctx) ZSTD_freeCCtx(ctx); }
};

void WriteAll(HANDLE outHandle, const uint8_t* data, size_t size) {
    while (size > 0) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(size, 1u << 20));
        if (TestWriteShouldFail(chunk)) throw Error(HRESULT_FROM_WIN32(ERROR_DISK_FULL), Message::Make(L"core.disk_full_archive"));
        DWORD written = 0;
        if (!WriteFile(outHandle, data, chunk, &written, nullptr) || written == 0) {
            const DWORD err = GetLastError();
            const Error probe(HRESULT_FROM_WIN32(err), std::string());
            throw Error(HRESULT_FROM_WIN32(err), probe.diskFull() ? Message::Make(L"core.disk_full_archive") : Message::Make(L"core.create_failed"));
        }
        data += written;
        size -= written;
    }
}

}  // namespace

int ZstdLevelFor(Profile profile, int level) {
    if (level >= 0) {
        constexpr int kLevels[] = {1, 1, 2, 3, 4, 6, 9, 12, 16, 19};
        return kLevels[std::clamp(level, 0, 9)];
    }
    switch (profile) {
        case Profile::Fastest: return 1;
        case Profile::Smallest: return 19;
        default: return 3;
    }
}

void CompressHandleToZstd(HANDLE inHandle, HANDLE outHandle, const ZstdOptions& options) {
    CCtxGuard guard;
    if (!guard.ctx) throw Error(E_OUTOFMEMORY, Message::Make(L"core.create_failed"));

    if (ZSTD_isError(ZSTD_CCtx_setParameter(guard.ctx, ZSTD_c_compressionLevel, options.level)) ||
        ZSTD_isError(ZSTD_CCtx_setParameter(guard.ctx, ZSTD_c_checksumFlag, 1)))
        throw Error(E_FAIL, Message::Make(L"core.create_failed"));

    unsigned workers = options.threads;
    if (workers == 0 && options.pledgedSize >= (2ull << 20))
        workers = std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
    if (workers > 1)
        ZSTD_CCtx_setParameter(guard.ctx, ZSTD_c_nbWorkers, static_cast<int>(workers));

    if (options.pledgedSize > 0)
        ZSTD_CCtx_setPledgedSrcSize(guard.ctx, options.pledgedSize);

    constexpr size_t kInChunk = 128u << 10;
    std::vector<uint8_t> inBuf(kInChunk);
    std::vector<uint8_t> outBuf(ZSTD_CStreamOutSize());
    uint64_t readTotal = 0;

    for (;;) {
        DWORD nRead = 0;
        if (!ReadFile(inHandle, inBuf.data(), static_cast<DWORD>(inBuf.size()), &nRead, nullptr))
            throw Error(HRESULT_FROM_WIN32(GetLastError()), Message::Make(L"core.create_failed"));
        readTotal += nRead;

        const ZSTD_EndDirective mode = nRead == 0 ? ZSTD_e_end : ZSTD_e_continue;
        ZSTD_inBuffer input{inBuf.data(), nRead, 0};
        for (;;) {
            ZSTD_outBuffer output{outBuf.data(), outBuf.size(), 0};
            const size_t remaining = ZSTD_compressStream2(guard.ctx, &output, &input, mode);
            if (ZSTD_isError(remaining)) throw Error(E_FAIL, Message::Make(L"core.create_failed"));
            if (output.pos > 0) WriteAll(outHandle, outBuf.data(), output.pos);
            if (options.progress && !options.progress(readTotal, options.pledgedSize))
                throw Error(E_ABORT, Message::Make(L"core.cancelled"));
            if (mode == ZSTD_e_end) {
                if (remaining == 0) return;
            } else if (input.pos >= input.size) {
                break;
            }
        }
    }
}

}  // namespace lycan
