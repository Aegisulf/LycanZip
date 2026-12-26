#include "lycan/repack.h"

#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <fstream>

#include "lycan/error.h"
#include "lycan/extract.h"
#include "lycan/junk.h"
#include "lycan/security.h"
#include "lycan/tempdir.h"
#include "lycan/update.h"
#include "lycan/zipcomment.h"

namespace lycan {
namespace fs = std::filesystem;
namespace {

std::wstring Lower(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

uint64_t CountRegularFiles(const std::vector<fs::path>& inputs) {
    uint64_t n = 0;
    std::error_code ec;
    for (auto const& in : inputs) {
        const fs::path lp = ToLongPath(in);
        if (fs::is_directory(lp, ec)) {
            for (fs::recursive_directory_iterator it(lp, fs::directory_options::skip_permission_denied, ec), end; it != end && !ec; it.increment(ec)) {
                std::error_code e2;
                if (it->is_regular_file(e2)) ++n;
            }
        } else if (fs::is_regular_file(lp, ec)) {
            ++n;
        }
    }
    return n;
}

uint64_t SizeOf(const std::vector<fs::path>& files) {
    uint64_t n = 0;
    std::error_code ec;
    for (auto const& f : files) n += fs::file_size(ToLongPath(f), ec);
    return n;
}

// The scratch folder of one repack; removed with everything in it when the repack ends (also on failure and cancel)
struct ScratchFolder {
    fs::path dir;
    ~ScratchFolder() {
        if (dir.empty()) return;
        std::error_code ec;
        fs::remove_all(ToLongPath(dir), ec);
    }
};

// The mark of the web of the old archive goes to the new one (a downloaded archive stays "downloaded")
std::string ReadZoneIdentifier(const fs::path& file) {
    std::ifstream in(ToLongPath(file).wstring() + L":Zone.Identifier", std::ios::binary);
    if (!in) return {};
    return std::string((std::istreambuf_iterator<char>(in)), {});
}

void WriteZoneIdentifier(const fs::path& file, const std::string& zone) {
    if (zone.empty() || !ReadZoneIdentifier(file).empty()) return;
    std::ofstream out(ToLongPath(file).wstring() + L":Zone.Identifier", std::ios::binary | std::ios::trunc);
    out.write(zone.data(), static_cast<std::streamsize>(zone.size()));
}

// Maps the progress of one phase (its own done / total) into its share of the whole
ProgressFn Phase(const ProgressFn& all, int phase, int phases) {
    if (!all) return {};
    return [all, phase, phases](uint64_t done, uint64_t total) {
        constexpr uint64_t kScale = 1000000;
        const uint64_t part = total ? std::min<uint64_t>(kScale, done * kScale / total) : 0;
        return all(static_cast<uint64_t>(phase) * kScale + part, static_cast<uint64_t>(phases) * kScale);
    };
}

}  // namespace

bool WritableTypeOf(const ArchiveSource& src, ArchiveType& type) {
    const std::wstring f = Lower(src.FormatName());
    if (f == L"zip") type = ArchiveType::Zip;
    else if (f == L"7z") type = ArchiveType::SevenZip;
    else if (f == L"tar") type = ArchiveType::Tar;
    else if (f == L"tar (gzip)") type = ArchiveType::TarGz;
    else if (f == L"tar (xz)") type = ArchiveType::TarXz;
    else if (f == L"tar (bzip2)") type = ArchiveType::TarBz2;
    else if (f == L"tar (zstd)") type = ArchiveType::TarZst;
    else return false;
    return true;
}

RepackReport RepackArchive(const fs::path& archive, const fs::path& output, const RepackOptions& o) {
    RepackReport rep;
    std::error_code ec;
    if (!fs::exists(ToLongPath(archive), ec))
        throw Error(HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), Message::Make(L"core.archive_not_found", archive.wstring()));
    if (!o.inPlace && fs::equivalent(ToLongPath(archive), ToLongPath(output), ec))
        throw Error(E_INVALIDARG, "the new archive cannot be the old one (use inPlace)");
    fs::path target = o.inPlace ? fs::path(archive.wstring() + L".lycantmp") : output;
    const std::string zone = ReadZoneIdentifier(archive);
    const int phases = 3;   // unpack, pack, test

    // 1. unpack the whole archive into a scratch folder of its own
    OpenOptions oo = o.open;
    oo.tempDir = o.scratch;
    auto src = ArchiveSource::Open(archive, oo);
    const NameEncodingInfo srcNames = src->NameEncoding();
    const ZipCommentInfo oldComment = ReadZipComment(archive, srcNames.applicable ? srcNames.codepage : 0);
    {
        ArchiveType srcType = ArchiveType::Zip;
        const bool sameFormat = src->Caps().canModify && WritableTypeOf(*src, srcType) && srcType == o.compress.type;
        std::wstring openPw;
        const bool haveOpenPw = o.open.password && o.open.password(openPw);
        const bool sameEncryption = (!src->Caps().encrypted && o.compress.password.empty()) ||
                                    (src->Caps().encrypted && haveOpenPw && !o.compress.password.empty() && openPw == o.compress.password);
        const bool useFastPath = (o.stripJunk || o.unwrapSingleDir) && sameFormat && sameEncryption &&
                                 o.compress.volumeSize == 0 && !o.skipDamaged;
        if (useFastPath) {
            const bool legacyNames = src->NameEncoding().applicable;
            src.reset();
            UpdateOptions uo;
            uo.compress = o.compress;
            if (uo.compress.tempDir.empty()) uo.compress.tempDir = o.scratch;
            uo.nameCodepage = o.open.nameCodepage;
            uo.rewriteNames = legacyNames;
            uo.stripJunk = o.stripJunk;
            uo.unwrapSingleDir = o.unwrapSingleDir;
            uo.verify = o.test || o.inPlace;
            uo.output = o.inPlace ? fs::path{} : output;
            uo.progress = o.progress;
            const UpdateReport ur = UpdateArchive(archive, {}, uo);
            rep.changed = ur.changed;
            rep.junkRemoved = ur.deleted;
            rep.unwrappedRoot = ur.unwrappedRoot;
            rep.archiveBefore = ur.archiveBefore;
            rep.archiveAfter = ur.archiveAfter;
            rep.tested = ur.changed && uo.verify;
            rep.warnings = ur.warnings;
            rep.errors = ur.errors;
            if (ur.changed) {
                rep.output = o.inPlace ? archive : output;
                rep.outputs = {rep.output};
            }
            return rep;
        }
    }
    {
        std::vector<fs::path> parts{archive};
        rep.archiveBefore = SizeOf(parts);
    }
    uint64_t unpacked = 0;
    for (auto const& e : src->Entries()) unpacked = e.size > UINT64_MAX - unpacked ? UINT64_MAX : unpacked + e.size;  // no wrap round
    ScratchFolder work;
    {
        const fs::path base = ScratchDirectory(o.scratch);
        uint64_t have = 0;
        const uint64_t need = unpacked > UINT64_MAX - (1u << 20) ? UINT64_MAX : unpacked + (1u << 20);
        if (ScratchFreeBytes(base, have) && need > have) throw Error(Error::kTempSpace, MakeTempSpaceMessage(need, have, base));
        work.dir = base / (L"lycan_repack_" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64()));
        fs::create_directories(ToLongPath(work.dir), ec);
        if (ec) throw Error(HRESULT_FROM_WIN32(ec.value()), Message::Make(L"core.cannot_create_temp_file", work.dir.wstring()));
    }
    ExtractOptions eo;
    eo.overwrite = OverwriteMode::Fail;
    eo.password = o.open.password;
    eo.progress = Phase(o.progress, 0, phases);
    eo.keepDamaged = false;      // a damaged item is left out (skipDamaged) or the whole repack fails
    eo.propagateMotw = false;    // the new archive gets the mark itself (CopyZoneIdentifier)
    const ExtractReport ex = ExtractTo(*src, work.dir, eo);
    if (ex.wrongPassword) throw Error(Error::kWrongPassword, Message::Make(L"core.wrong_password", archive.wstring()));
    if (!ex.ok() && !o.skipDamaged)
        throw Error(E_FAIL, Message::Make(L"core.repack_damaged", static_cast<uint64_t>(ex.errors.size())));
    for (auto const& m : ex.errors) rep.skipped.push_back(m);
    for (auto const& m : ex.rejected) rep.skipped.push_back(m);
    rep.files = ex.files;
    rep.dirs = ex.dirs;
    rep.bytes = ex.bytes;
    src.reset();   // closed: an archive replaced in place must not be open

    // 2. normalize if requested, then pack it again
    if (o.stripJunk) {
        std::vector<fs::path> junkPaths;
        for (fs::recursive_directory_iterator it(ToLongPath(work.dir), fs::directory_options::skip_permission_denied, ec), end;
             it != end && !ec; it.increment(ec)) {
            const fs::path p = it->path();
            const std::wstring rel = p.lexically_relative(ToLongPath(work.dir)).wstring();
            const std::wstring fname = p.filename().wstring();
            if (IsMacMetadataPath(rel)) {
                junkPaths.push_back(p);
                if (it->is_directory(ec)) it.disable_recursion_pending();
            } else if (!it->is_directory(ec) && (IsThumbsDbName(fname) || IsDesktopIniName(fname))) {
                junkPaths.push_back(p);
            }
        }
        for (auto const& jp : junkPaths) {
            std::error_code de;
            if (fs::is_directory(jp, de)) {
                const auto removed = fs::remove_all(jp, de);
                if (!de && removed > 0) rep.junkRemoved += removed;
            } else {
                SetFileAttributesW(jp.c_str(), FILE_ATTRIBUTE_NORMAL);
                if (fs::remove(jp, de)) ++rep.junkRemoved;
            }
        }
    }
    std::vector<fs::path> inputs;
    for (auto const& d : fs::directory_iterator(ToLongPath(work.dir), ec)) inputs.push_back(d.path());
    if (o.unwrapSingleDir && inputs.size() == 1 && fs::is_directory(ToLongPath(inputs[0]), ec)) {
        std::vector<fs::path> inner;
        for (auto const& d : fs::directory_iterator(ToLongPath(inputs[0]), ec)) inner.push_back(d.path());
        if (!inner.empty()) {
            inputs = std::move(inner);
            rep.unwrappedRoot = true;
        }
    }
    const uint64_t expectedFiles = o.stripJunk ? CountRegularFiles(inputs) : rep.files;
    CompressOptions co = o.compress;
    if (co.type == ArchiveType::Zip && co.zipComment.empty() && oldComment.isZip && !oldComment.raw.empty()) {
        // the comment of the old zip goes to the new one (when it still fits after the conversion to UTF-8)
        try {
            (void)EncodeZipComment(oldComment.text);
            co.zipComment = oldComment.text;
        } catch (const Error&) {
            rep.warnings.push_back(Message::Make(L"core.zip_comment_not_kept"));
        }
    }
    co.overwrite = o.inPlace;    // the scratch file next to the archive may be left from an earlier attempt
    co.pathMode = PathMode::Relative;
    co.skipThumbsDb = false;     // the archive had them: they stay
    if (co.tempDir.empty()) co.tempDir = o.scratch;
    if (o.inPlace) co.volumeSize = 0;
    co.progress = Phase(o.progress, 1, phases);
    CompressReport cr;
    try {
        cr = CreateArchive(target, inputs, co);
    } catch (...) {
        if (o.inPlace) fs::remove(ToLongPath(target), ec);
        throw;
    }
    for (auto const& m : cr.warnings) rep.warnings.push_back(m);
    for (auto const& m : cr.errors) rep.errors.push_back(m);
    rep.outputs = cr.outputs.empty() ? std::vector<fs::path>{target} : cr.outputs;
    auto removeNew = [&] { for (auto const& f : rep.outputs) fs::remove(ToLongPath(f), ec); };
    if (!cr.ok() && o.inPlace) {
        removeNew();
        throw Error(E_FAIL, Message::Make(L"core.repack_test_failed"));
    }

    // 3. test the new archive; in place it replaces the old one only when it passes
    if (o.test || o.inPlace) {
        TestReport tr;
        try {
            OpenOptions to;
            to.tempDir = o.scratch;
            if (!co.password.empty()) {
                const std::wstring pw = co.password;
                to.password = [pw](std::wstring& out) { out = pw; return true; };
            }
            auto fresh = ArchiveSource::Open(rep.outputs.front(), to);
            ExtractOptions te;
            te.password = to.password;
            te.progress = Phase(o.progress, 2, phases);
            tr = TestArchive(*fresh, te);
        } catch (Error const& e) {
            if (e.cancelled()) { removeNew(); throw; }
            tr.errors.push_back(e.message());
        }
        rep.tested = true;
        if (!tr.ok()) {
            if (o.inPlace) {
                removeNew();
                throw Error(E_FAIL, Message::Make(L"core.repack_test_failed"));
            }
            for (auto const& m : tr.errors) rep.errors.push_back(m);
        } else if (tr.files != expectedFiles) {
            rep.warnings.push_back(Message::Make(L"core.repack_count_mismatch", tr.files, expectedFiles));
        }
    }

    if (o.inPlace) {
        const BOOL swapped = ReplaceFileW(ToLongPath(archive).c_str(), ToLongPath(target).c_str(), nullptr,
                                          REPLACEFILE_IGNORE_MERGE_ERRORS | REPLACEFILE_IGNORE_ACL_ERRORS, nullptr, nullptr);
        if (!swapped) {
            const DWORD err = GetLastError();
            removeNew();
            throw Error(HRESULT_FROM_WIN32(err), Message::Make(L"core.cannot_replace_archive", archive.wstring()));
        }
        rep.outputs = {archive};
    }
    for (auto const& out : rep.outputs) WriteZoneIdentifier(out, zone);  // every volume: each one can be extracted on its own
    rep.output = rep.outputs.front();
    rep.archiveAfter = SizeOf(rep.outputs);
    return rep;
}

}  // namespace lycan
