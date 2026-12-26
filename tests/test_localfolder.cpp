// A folder as a source of files: the list, reading by index, hidden and cloud files, going up, and what the previews read from
#include "no_dialogs.h"
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <fstream>

#include "lycan/error.h"
#include "lycan/localfolder.h"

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

struct StringSink : ByteSink {
    std::string s;
    void Write(const void* d, size_t n) override { s.append(static_cast<const char*>(d), n); }
};
static void Put(const fs::path& p, const std::string& text) { std::ofstream(p, std::ios::binary) << text; }
static const Entry* ByName(const LocalFolderSource& s, const wchar_t* name) {
    for (auto const& e : s.Entries()) if (e.path == name) return &e;
    return nullptr;
}

int main() {
    const fs::path root = fs::temp_directory_path() / (L"lycan_localfolder_" + std::to_wstring(GetCurrentProcessId()));
    fs::remove_all(root);
    fs::create_directories(root / L"子資料夾" / L"deep");
    Put(root / L"a.txt", "hello");
    Put(root / L"大.bin", std::string(700000, 'x'));
    Put(root / L"hidden.txt", "h");
    Put(root / L"system.txt", "s");
    SetFileAttributesW((root / L"hidden.txt").c_str(), FILE_ATTRIBUTE_HIDDEN);
    SetFileAttributesW((root / L"system.txt").c_str(), FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);

    auto src = LocalFolderSource::Open(root);
    EXPECT(src->Entries().size() == 3);   // one level only, nothing hidden
    EXPECT(!ByName(*src, L"deep") && !ByName(*src, L"hidden.txt") && !ByName(*src, L"system.txt"));
    const Entry* a = ByName(*src, L"a.txt");
    const Entry* dir = ByName(*src, L"子資料夾");
    const Entry* big = ByName(*src, L"大.bin");
    EXPECT(a && a->size == 5 && !a->isDir && a->mtimeFileTime != 0);
    EXPECT(dir && dir->isDir && dir->size == 0);
    for (size_t i = 0; i < src->Entries().size(); ++i) EXPECT(src->Entries()[i].index == i);
    LocalFolderSource::Options all;
    all.hidden = true;
    EXPECT(LocalFolderSource::Open(root, all)->Entries().size() == 4);
    all.system = true;
    EXPECT(LocalFolderSource::Open(root, all)->Entries().size() == 5);

    if (a && big) {
        StringSink s;
        src->ReadEntry(a->index, s);
        EXPECT(s.s == "hello");
        EXPECT(src->PathOf(a->index) == root / L"a.txt");
        StringSink b;
        src->ReadEntry(big->index, b);
        EXPECT(b.s.size() == 700000);
        // the callback can stop it
        StringSink c;
        bool cancelled = false;
        try { src->ReadEntry(big->index, c, [](uint64_t done, uint64_t) { return done == 0; }); }
        catch (Error const& e) { cancelled = e.cancelled(); }
        EXPECT(cancelled && c.s.size() < 700000);

        // The folder changes: the list that is open keeps its indices, so an index never means another file
        const uint32_t idx = a->index;
        EXPECT(src->SameList(*LocalFolderSource::Open(root)));
        Put(root / L"0-first.txt", "other");
        auto again = LocalFolderSource::Open(root);
        EXPECT(!src->SameList(*again));
        OpenOptions oo;
        oo.shared = src;
        StringSink d;
        OpenForReading(root, oo)->ReadEntry(idx, d);
        EXPECT(d.s == "hello");
        fs::remove(root / L"a.txt");
        bool failed = false;
        StringSink g;
        try { src->ReadEntry(idx, g); } catch (Error const& e) { failed = !e.cancelled(); }
        EXPECT(failed && g.s.empty());   // gone: an error, not the content of a neighbour
    }

    bool missing = false;
    try { LocalFolderSource::Open(root / L"nothing here"); } catch (Error const&) { missing = true; }
    EXPECT(missing);
    fs::create_directory(root / L"empty");
    EXPECT(LocalFolderSource::Open(root / L"empty")->Entries().empty());

    EXPECT(LocalFolderSource::OnlineOnly(FILE_ATTRIBUTE_OFFLINE) && LocalFolderSource::OnlineOnly(FILE_ATTRIBUTE_ARCHIVE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS));
    EXPECT(!LocalFolderSource::OnlineOnly(FILE_ATTRIBUTE_ARCHIVE | FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_REPARSE_POINT));

    EXPECT(FolderAbove(L"D:\\a\\b") == L"D:\\a");
    EXPECT(FolderAbove(L"D:\\a\\b\\") == L"D:\\a");
    EXPECT(FolderAbove(L"D:\\a") == L"D:\\");
    EXPECT(FolderAbove(L"D:\\").empty());
    EXPECT(FolderAbove(L"\\\\server\\share\\x") == L"\\\\server\\share");
    EXPECT(FolderAbove(L"\\\\server\\share").empty());

    EXPECT(IsSameOrBelow(L"D:\\A\\b", L"d:\\a") && IsSameOrBelow(L"D:\\a", L"D:\\a\\") && IsSameOrBelow(L"D:\\a", L"D:\\"));
    EXPECT(!IsSameOrBelow(L"D:\\ab", L"D:\\a") && !IsSameOrBelow(L"D:\\", L"D:\\a") && !IsSameOrBelow(L"D:\\a", L""));

    const fs::path here = L"D:\\a\\b";
    EXPECT(PathFromInput(L"  \"C:\\Program Files\\x y\\\" ", here) == L"C:\\Program Files\\x y");
    EXPECT(PathFromInput(L"C:/x/../y", here) == L"C:\\y" && PathFromInput(L"c", here) == L"D:\\a\\b\\c");
    EXPECT(PathFromInput(L"..", here) == L"D:\\a" && PathFromInput(L"..\\..\\..", here) == L"D:\\" && PathFromInput(L".", here) == here);
    EXPECT(PathFromInput(L"E:", here) == L"E:\\" && PathFromInput(L"E:\\", here) == L"E:\\" && PathFromInput(L"\\x", here) == L"D:\\x");
    EXPECT(PathFromInput(L"\\\\server\\share\\x\\", here) == L"\\\\server\\share\\x" && PathFromInput(L"\\\\server\\share", here) == L"\\\\server\\share");
    EXPECT(PathFromInput(L"%SystemDrive%\\x", here).wstring().find(L'%') == std::wstring::npos && PathFromInput(L"%no such%", here) == here / L"%no such%");
    EXPECT(PathFromInput(L" \"\" ", here).empty() && PathFromInput(L"", here).empty());

    SetFileAttributesW((root / L"system.txt").c_str(), FILE_ATTRIBUTE_NORMAL);
    fs::remove_all(root);
    std::printf(failures ? "%d failure(s)\n" : "localfolder: ok\n", failures);
    return failures ? 1 : 0;
}
