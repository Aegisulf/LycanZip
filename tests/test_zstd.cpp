// Zstandard (.zst / .tar.zst / .tzst) read + write tests via bundled libzstd + 7z.dll extraction.
#include "no_dialogs.h"
#include <windows.h>

#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <string>

#include "lycan/archive_source.h"
#include "lycan/compress.h"
#include "lycan/error.h"
#include "lycan/extract.h"
#include "lycan/repack.h"
#include "lycan/zstd_stream.h"

using namespace lycan;
namespace fs = std::filesystem;

static int failures = 0;
#define EXPECT(cond)                                                     \
    do {                                                                 \
        if (!(cond)) {                                                   \
            std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #cond); \
            ++failures;                                                  \
        }                                                                \
    } while (0)

static void WriteFile(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary).write(s.data(), static_cast<std::streamsize>(s.size()));
}

static std::string ReadFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}

int main() {
    const fs::path dir = fs::temp_directory_path() / (L"lycan_zstd_test_" + std::to_wstring(GetCurrentProcessId()));
    fs::remove_all(dir);
    const fs::path in = dir / L"in";
    const std::string payloadA(120000, 'Z');
    const std::string payloadB = "Hello Zstandard from LycanZip!\n0123456789\n";
    WriteFile(in / L"資料夾" / L"big.txt", payloadA);
    WriteFile(in / L"note.txt", payloadB);

    // 1. GuessArchiveType for .tar.zst and .tzst
    {
        ArchiveType t{};
        EXPECT(GuessArchiveType(dir / L"test.tar.zst", t) && t == ArchiveType::TarZst);
        EXPECT(GuessArchiveType(dir / L"test.TZST", t) && t == ArchiveType::TarZst);
    }

    // 2. CreateArchive (.tar.zst across profiles & Unicode names) -> Open -> TestArchive -> ExtractTo
    const fs::path tarZst = dir / L"sample.tar.zst";
    {
        CompressOptions co;
        co.type = ArchiveType::TarZst;
        co.profile = Profile::Balanced;
        uint64_t lastDone = 0, lastTotal = 0;
        co.progress = [&](uint64_t d, uint64_t t) { lastDone = d; lastTotal = t; return true; };
        auto rep = CreateArchive(tarZst, {in / L"資料夾", in / L"note.txt"}, co);
        EXPECT(rep.ok() && rep.files == 2 && fs::exists(tarZst) && rep.bytesOut > 0 && rep.bytesOut < payloadA.size());
        EXPECT(lastTotal > 0);

        auto src = ArchiveSource::Open(tarZst);
        ArchiveType wt{};
        EXPECT(_wcsicmp(src->FormatName().c_str(), L"tar (zstd)") == 0);
        EXPECT(WritableTypeOf(*src, wt) && wt == ArchiveType::TarZst);
        EXPECT(TestArchive(*src).ok());

        const fs::path outDir = dir / L"out_tar_zst";
        EXPECT(ExtractTo(*src, outDir).ok());
        EXPECT(ReadFile(outDir / L"資料夾" / L"big.txt") == payloadA);
        EXPECT(ReadFile(outDir / L"note.txt") == payloadB);
    }

    // 3. .tzst fastest & smallest profiles
    {
        const fs::path tzst = dir / L"fast.tzst";
        CompressOptions co;
        co.type = ArchiveType::TarZst;
        co.profile = Profile::Fastest;
        EXPECT(CreateArchive(tzst, {in / L"note.txt"}, co).ok() && TestArchive(*ArchiveSource::Open(tzst)).ok());

        const fs::path smallZst = dir / L"small.tar.zst";
        co.profile = Profile::Smallest;
        EXPECT(CreateArchive(smallZst, {in / L"資料夾"}, co).ok() && TestArchive(*ArchiveSource::Open(smallZst)).ok());
    }

    // 4. Single-file .zst stream compression + opening/extracting via 7z.dll
    {
        const fs::path rawSrc = in / L"single.bin";
        const std::string binData(64 * 1024, 'Q');
        WriteFile(rawSrc, binData);
        const fs::path singleZst = dir / L"single.bin.zst";
        HANDLE hIn = CreateFileW(rawSrc.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        HANDLE hOut = CreateFileW(singleZst.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        EXPECT(hIn != INVALID_HANDLE_VALUE && hOut != INVALID_HANDLE_VALUE);
        ZstdOptions zo;
        zo.level = ZstdLevelFor(Profile::Balanced, -1);
        zo.pledgedSize = binData.size();
        CompressHandleToZstd(hIn, hOut, zo);
        CloseHandle(hIn);
        CloseHandle(hOut);

        auto src = ArchiveSource::Open(singleZst);
        EXPECT(_wcsicmp(src->FormatName().c_str(), L"zstd") == 0);
        EXPECT(TestArchive(*src).ok());
        const fs::path outSingle = dir / L"out_single";
        EXPECT(ExtractTo(*src, outSingle).ok());
        EXPECT(ReadFile(outSingle / L"single.bin") == binData);
    }

    // 5. RepackArchive round-trip: .tar.zst -> .zip -> .tar.zst
    {
        const fs::path asZip = dir / L"repack.zip";
        RepackOptions ro;
        ro.compress.type = ArchiveType::Zip;
        EXPECT(RepackArchive(tarZst, asZip, ro).ok());

        const fs::path backZst = dir / L"repack_back.tar.zst";
        ro.compress.type = ArchiveType::TarZst;
        auto repBack = RepackArchive(asZip, backZst, ro);
        EXPECT(repBack.ok() && repBack.tested && fs::exists(backZst));
        const fs::path outBack = dir / L"out_back";
        EXPECT(ExtractTo(*ArchiveSource::Open(backZst), outBack).ok());
        EXPECT(ReadFile(outBack / L"note.txt") == payloadB);
    }

    // 6. Corrupt / truncated .tar.zst fails verification
    {
        std::string bytes = ReadFile(tarZst);
        EXPECT(bytes.size() > 20);
        bytes.resize(bytes.size() - 12);
        const fs::path bad = dir / L"corrupt.tar.zst";
        WriteFile(bad, bytes);
        bool ok = true;
        try { ok = TestArchive(*ArchiveSource::Open(bad)).ok(); } catch (const Error&) { ok = false; }
        EXPECT(!ok);
    }

    std::error_code ec;
    fs::remove_all(dir, ec);
    if (failures == 0) std::puts("test_zstd: all passed");
    return failures ? 1 : 0;
}
