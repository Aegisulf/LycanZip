#include "lycan/localfolder.h"

#include <windows.h>
#include <shlwapi.h>

#include "lycan/error.h"
#include "lycan/security.h"

namespace lycan {
namespace fs = std::filesystem;

namespace {
uint64_t U64(DWORD high, DWORD low) { return (static_cast<uint64_t>(high) << 32) | low; }
}  // namespace

std::shared_ptr<LocalFolderSource> LocalFolderSource::Open(const fs::path& dir, const Options& options) {
    auto src = std::make_shared<LocalFolderSource>();
    src->dir_ = dir;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW((ToLongPath(dir) / L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD err = GetLastError();
        // the root of an empty drive has no "." and "..", so nothing is found there
        if (err == ERROR_FILE_NOT_FOUND) return src;
        throw Error(HRESULT_FROM_WIN32(err), Message::Make(L"core.cannot_list_folder", dir.wstring()));
    }
    do {
        const std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        const DWORD a = fd.dwFileAttributes;
        if ((a & FILE_ATTRIBUTE_HIDDEN) && !((a & FILE_ATTRIBUTE_SYSTEM) ? options.system : options.hidden)) continue;
        Entry e;
        e.index = static_cast<uint32_t>(src->entries_.size());
        e.path = name;
        e.isDir = (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
        e.size = e.isDir ? 0 : U64(fd.nFileSizeHigh, fd.nFileSizeLow);
        e.mtimeFileTime = U64(fd.ftLastWriteTime.dwHighDateTime, fd.ftLastWriteTime.dwLowDateTime);
        e.attributes = a;
        src->entries_.push_back(std::move(e));
    } while (FindNextFileW(h, &fd));
    const DWORD err = GetLastError();
    FindClose(h);
    if (err != ERROR_NO_MORE_FILES)   // half a list must not look like the whole folder
        throw Error(HRESULT_FROM_WIN32(err), Message::Make(L"core.cannot_list_folder", dir.wstring()));
    return src;
}

void LocalFolderSource::ReadEntry(uint32_t index, ByteSink& sink, const ProgressFn& progress) {
    const fs::path file = PathOf(index);
    HANDLE h = CreateFileW(ToLongPath(file).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD err = GetLastError();
        throw Error(HRESULT_FROM_WIN32(err), Message::Make(L"core.cannot_read_file", file.wstring(), std::to_wstring(err)));
    }
    struct Closer { HANDLE h; ~Closer() { CloseHandle(h); } } closer{h};
    const uint64_t total = entries_[index].size;
    uint64_t done = 0;
    std::vector<char> buf(256 * 1024);
    for (;;) {
        if (progress && !progress(done, total)) throw Error(E_ABORT, "cancelled");
        DWORD got = 0;
        if (!ReadFile(h, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr)) {
            const DWORD err = GetLastError();
            throw Error(HRESULT_FROM_WIN32(err), Message::Make(L"core.cannot_read_file", file.wstring(), std::to_wstring(err)));
        }
        if (got == 0) return;
        sink.Write(buf.data(), got);
        done += got;
    }
}

bool LocalFolderSource::OnlineOnly(uint32_t attributes) {
    return (attributes & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS)) != 0;
}

bool LocalFolderSource::SameList(const LocalFolderSource& other) const {
    if (entries_.size() != other.entries_.size()) return false;
    for (size_t i = 0; i < entries_.size(); ++i) {
        const Entry &a = entries_[i], &b = other.entries_[i];
        if (a.path != b.path || a.size != b.size || a.mtimeFileTime != b.mtimeFileTime || a.attributes != b.attributes) return false;
    }
    return true;
}

fs::path FolderAbove(const fs::path& dir) {
    if (dir.empty() || PathIsRootW(dir.c_str())) return {};
    fs::path clean = dir.has_filename() ? dir : dir.parent_path();   // without the '\' at the end
    if (PathIsRootW(clean.c_str())) return {};
    return clean.parent_path();
}

fs::path PathFromInput(std::wstring text, const fs::path& folder) {
    const auto trim = [&](const wchar_t* what) {
        text.erase(0, text.find_first_not_of(what));
        text.erase(text.find_last_not_of(what) + 1);
    };
    trim(L" \t\r\n\"");
    if (text.empty()) return {};
    if (const DWORD n = ExpandEnvironmentStringsW(text.c_str(), nullptr, 0)) {
        std::wstring full(n, L'\0');
        full.resize(ExpandEnvironmentStringsW(text.c_str(), full.data(), n) - 1);
        text = std::move(full);
    }
    fs::path p = text;
    if (p.has_root_name() && !p.has_root_directory()) p = p.root_name() / L"\\" / p.relative_path();   // "D:" means the drive, not the folder some program was in last
    p = (folder / p).lexically_normal();
    return p.has_filename() || p == p.root_path() ? p : p.parent_path();   // without the backslash at the end
}

bool IsSameOrBelow(const fs::path& path, const fs::path& folder) {
    std::wstring p = path.wstring(), f = folder.wstring();
    while (!p.empty() && p.back() == L'\\') p.pop_back();
    while (!f.empty() && f.back() == L'\\') f.pop_back();
    if (f.empty() || p.size() < f.size()) return false;
    if (CompareStringOrdinal(p.c_str(), static_cast<int>(f.size()), f.c_str(), static_cast<int>(f.size()), TRUE) != CSTR_EQUAL) return false;
    return p.size() == f.size() || p[f.size()] == L'\\';
}

std::shared_ptr<IFileSource> OpenForReading(const fs::path& file, const OpenOptions& options) {
    if (options.shared) return options.shared;
    return ArchiveSource::Open(file, options);
}

}  // namespace lycan
