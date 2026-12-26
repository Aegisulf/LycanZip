#pragma once
// Changes to files on the disk the way File Explorer makes them (IFileOperation): Windows shows the progress, asks about names that
// exist and about rights, and Explorer can undo it.
#include <windows.h>

#include <filesystem>
#include <string>
#include <vector>

namespace lycan {

enum class FileOpKind { Copy, Move, Recycle, Delete, Rename, NewFolder };

struct FileOp {
    FileOpKind kind = FileOpKind::Copy;
    std::vector<std::filesystem::path> items;   // absolute; Rename: one; NewFolder: none
    std::filesystem::path into;                 // Copy, Move, NewFolder: the folder that receives them
    std::wstring name;                          // Rename, NewFolder: the new name
};

struct FileOpResult {
    size_t done = 0;                                // how many of the items were dealt with (looked up on the disk afterwards)
    std::vector<std::filesystem::path> created;     // what the items are called now (Copy, Move, Rename, NewFolder)
    bool cancelled = false;                         // the user stopped it, or skipped something
    HRESULT error = S_OK;                           // it did not even start (what goes wrong later, Windows has told the user)
};

// Runs on the calling thread until everything is done (a thread without COM, or a single-threaded apartment). Delete asks nothing.
// quiet: no window at all, a name that exists is replaced (tests).
FileOpResult RunFileOp(HWND owner, const FileOp& op, bool quiet = false);

// The items that would really change when they are dropped on `into`: none of them when a folder would go into itself; a move leaves
// out what is there already.
std::vector<std::filesystem::path> ItemsToTransfer(const std::vector<std::filesystem::path>& items, const std::filesystem::path& into, bool move);

}  // namespace lycan
