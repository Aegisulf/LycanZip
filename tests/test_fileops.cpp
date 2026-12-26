// Copy, move, rename, new folder and delete through IFileOperation, in a folder of its own (nothing goes to the Recycle Bin of the user)
#include "no_dialogs.h"
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <iterator>

#include "lycan/fileops.h"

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

static void Put(const fs::path& p, const std::string& text) { std::ofstream(p, std::ios::binary) << text; }
static std::string Get(const fs::path& p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
static FileOpResult Run(FileOpKind kind, std::vector<fs::path> items, fs::path into = {}, std::wstring name = {}) {
    return RunFileOp(nullptr, FileOp{kind, std::move(items), std::move(into), std::move(name)}, true);
}

int main() {
    const fs::path root = fs::canonical(fs::temp_directory_path()) / (L"lycan_fileops_" + std::to_wstring(GetCurrentProcessId()));
    fs::remove_all(root);
    const fs::path a = root / L"甲", b = root / L"b";
    fs::create_directories(a / L"dir" / L"deep");
    fs::create_directories(b);
    Put(a / L"檔.txt", "one");
    Put(a / L"dir" / L"deep" / L"x.txt", "deep");

    // copy: a file and a folder with what is in it; the originals stay; only the items themselves are reported
    auto r = Run(FileOpKind::Copy, {a / L"檔.txt", a / L"dir"}, b);
    EXPECT(r.error == S_OK && !r.cancelled && r.done == 2 && r.created.size() == 2);
    EXPECT(Get(b / L"檔.txt") == "one" && Get(b / L"dir" / L"deep" / L"x.txt") == "deep" && fs::exists(a / L"dir" / L"deep" / L"x.txt"));

    // a copy next to the original gets another name
    r = Run(FileOpKind::Copy, {a / L"檔.txt"}, a);
    EXPECT(r.done == 1 && r.created.size() == 1);
    if (r.created.size() == 1) EXPECT(r.created[0] != a / L"檔.txt" && Get(r.created[0]) == "one" && Get(a / L"檔.txt") == "one");

    // rename (also when only the case changes), new folder
    r = Run(FileOpKind::Rename, {b / L"檔.txt"}, {}, L"new.txt");
    EXPECT(r.done == 1 && r.created.size() == 1 && r.created[0] == b / L"new.txt" && Get(b / L"new.txt") == "one" && !fs::exists(b / L"檔.txt"));
    r = Run(FileOpKind::Rename, {b / L"new.txt"}, {}, L"NEW.txt");
    EXPECT(r.done == 1 && r.created.size() == 1 && r.created[0].filename() == L"NEW.txt");
    r = Run(FileOpKind::NewFolder, {}, b, L"資料");
    EXPECT(r.done == 1 && r.created.size() == 1 && r.created[0] == b / L"資料" && fs::is_directory(b / L"資料"));

    // move
    r = Run(FileOpKind::Move, {b / L"NEW.txt", b / L"dir"}, b / L"資料");
    EXPECT(r.done == 2 && r.created.size() == 2 && Get(b / L"資料" / L"dir" / L"deep" / L"x.txt") == "deep" && !fs::exists(b / L"dir") && !fs::exists(b / L"NEW.txt"));

    // one item is gone: an error, and nothing at all is done
    r = Run(FileOpKind::Move, {a / L"檔.txt", a / L"gone.txt"}, b);
    EXPECT(FAILED(r.error) && r.done == 0 && fs::exists(a / L"檔.txt"));
    // the folder that should receive it is gone
    r = Run(FileOpKind::Copy, {a / L"檔.txt"}, root / L"nowhere");
    EXPECT(FAILED(r.error) && !fs::exists(root / L"nowhere"));
    r = Run(FileOpKind::Delete, {});
    EXPECT(r.error == S_OK && r.done == 0);

    // delete: a file that is in use stays and is not counted
    HANDLE h = CreateFileW((b / L"資料" / L"NEW.txt").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    EXPECT(h != INVALID_HANDLE_VALUE);
    r = Run(FileOpKind::Delete, {b / L"資料" / L"NEW.txt"});
    EXPECT(r.done == 0 && fs::exists(b / L"資料" / L"NEW.txt"));
    CloseHandle(h);
    r = Run(FileOpKind::Delete, {b / L"資料"});
    EXPECT(r.done == 1 && !fs::exists(b / L"資料"));

    // what a drop would change
    const fs::path f = L"C:\\x\\f.txt", d = L"C:\\x\\d";
    EXPECT(ItemsToTransfer({f, d}, L"C:\\x", true).empty());
    EXPECT(ItemsToTransfer({f, d}, L"c:\\X\\", false).size() == 2);
    EXPECT(ItemsToTransfer({f, d}, L"C:\\x\\d", true).empty());          // a folder onto itself
    EXPECT(ItemsToTransfer({d}, L"C:\\x\\d\\deep", false).empty());      // ... or into itself
    EXPECT(ItemsToTransfer({f, d}, L"C:\\x\\d2", true).size() == 2);
    EXPECT((ItemsToTransfer({f, L"C:\\y\\g"}, L"C:\\x", true) == std::vector<fs::path>{L"C:\\y\\g"}));
    EXPECT(ItemsToTransfer({L"C:\\f.txt"}, L"C:\\", true).empty());

    fs::remove_all(root);
    if (failures == 0) std::printf("fileops: ok\n");
    return failures ? 1 : 0;
}
