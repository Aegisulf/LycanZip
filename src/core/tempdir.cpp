#include "lycan/tempdir.h"

#include <windows.h>

#include <algorithm>
#include <atomic>

#include "lycan/error.h"
#include "lycan/security.h"
#include "lycan/testhooks.h"

namespace fs = std::filesystem;

namespace lycan {

std::string ToUtf8(std::wstring_view w);  // util.cpp

namespace {
std::wstring FromUtf8(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
}  // namespace

fs::path ScratchDirectory(const fs::path& custom) {
    if (!custom.empty()) {
        std::error_code ec;
        fs::create_directories(custom, ec);
        if (fs::is_directory(custom, ec)) return custom;
    }
    wchar_t tmp[MAX_PATH + 2];
    const DWORD n = GetTempPathW(MAX_PATH + 1, tmp);
    if (n == 0 || n > MAX_PATH) return fs::path{};
    return fs::path(std::wstring(tmp, n));
}

bool ScratchFreeBytes(const fs::path& dir, uint64_t& freeBytes) {
    static const uint64_t fromEnv = [] {
        wchar_t buf[32];
        return GetEnvironmentVariableW(L"LYCAN_TEST_FREE_SPACE", buf, 32) > 0 ? _wcstoui64(buf, nullptr, 10) : uint64_t{0};
    }();
    if (fromEnv) {
        freeBytes = fromEnv;
        return true;
    }
    return QueryFreeSpace(dir.c_str(), freeBytes);
}

std::vector<LocalVolume> LocalFixedVolumes() {
    std::vector<LocalVolume> v;
    const DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        const std::wstring root = std::wstring(1, static_cast<wchar_t>(L'A' + i)) + L":\\";
        if (GetDriveTypeW(root.c_str()) != DRIVE_FIXED) continue;
        ULARGE_INTEGER avail{};
        if (!GetDiskFreeSpaceExW(root.c_str(), &avail, nullptr, nullptr)) continue;
        v.push_back({root, avail.QuadPart});
    }
    std::sort(v.begin(), v.end(), [](const LocalVolume& a, const LocalVolume& b) { return a.freeBytes > b.freeBytes; });
    return v;
}

bool IsSlowLocation(const fs::path& dir) {
    std::wstring s = dir.wstring();
    if (s.rfind(L"\\\\?\\UNC\\", 0) == 0) return true;   // a UNC share in the long form
    if (s.rfind(L"\\\\?\\", 0) == 0) s.erase(0, 4);      // \\?\C:\... is a local path in the long form
    if (s.rfind(L"\\\\", 0) == 0) return true;           // UNC share
    std::wstring root = fs::path(s).root_path().wstring();
    if (root.empty()) return false;
    const UINT t = GetDriveTypeW(root.c_str());
    return t == DRIVE_REMOTE || t == DRIVE_REMOVABLE || t == DRIVE_CDROM;
}

Message MakeTempSpaceMessage(uint64_t need, uint64_t have, const fs::path& dir) {
    // args 0..2 are shown ({0} MB needed, {1} MB left, {2} the folder), 3 and 4 give the exact numbers back to the program
    const uint64_t needMB = (need >> 20) + ((need & ((1u << 20) - 1)) != 0);   // rounded up, without overflow
    return Message::Make(need ? L"core.temp_space_need" : L"core.temp_space_full", needMB, have >> 20, dir.wstring(), need, have);
}

bool ParseTempSpaceMessage(const Message& message, uint64_t& need, uint64_t& have, std::wstring& dir) {
    if ((message.id != L"core.temp_space_need" && message.id != L"core.temp_space_full") || message.args.size() < 5) return false;
    dir = message.args[2];
    need = _wcstoui64(message.args[3].c_str(), nullptr, 10);
    have = _wcstoui64(message.args[4].c_str(), nullptr, 10);
    return true;
}

bool PutInPlace(const fs::path& tmp, const fs::path& out) {  // (see tempdir.h)
    const fs::path from = ToLongPath(tmp), to = ToLongPath(out);
    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    const DWORD err = GetLastError();
    if (GetFileAttributesW(to.c_str()) == INVALID_FILE_ATTRIBUTES) { SetLastError(err); return false; }
    static std::atomic<unsigned> seq{0};  // several in one process at once
    const fs::path aside = ToLongPath(fs::path(out.wstring() + L".lycanold-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++seq)));
    if (!MoveFileExW(to.c_str(), aside.c_str(), 0)) return false;
    if (!MoveFileExW(from.c_str(), to.c_str(), 0)) {
        const DWORD err2 = GetLastError();
        MoveFileExW(aside.c_str(), to.c_str(), 0);
        SetLastError(err2);
        return false;
    }
    SetFileAttributesW(aside.c_str(), FILE_ATTRIBUTE_NORMAL);
    DeleteFileW(aside.c_str());  // still open here: it goes when the last handle is closed
    return true;
}

}  // namespace lycan
