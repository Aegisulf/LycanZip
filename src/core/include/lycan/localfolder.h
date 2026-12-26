#pragma once
// A folder on the disk as a source of files (the "Browse folders" view): one level, listed once.
#include <filesystem>
#include <memory>
#include <vector>

#include "lycan/archive_source.h"
#include "lycan/vfs.h"

namespace lycan {

// The list never changes after Open: the previews read by the index of an entry, so they must share the very list that is on the
// screen (a folder that is listed again can have other files at the same indices). ReadEntry can be called from several threads.
class LocalFolderSource final : public IFileSource {
public:
    struct Options {
        bool hidden = false;     // include hidden items
        bool system = false;     // include protected system items (hidden + system), as the setting of Explorer
    };
    // Throws lycan::Error when the folder cannot be listed.
    static std::shared_ptr<LocalFolderSource> Open(const std::filesystem::path& dir, const Options& options);
    static std::shared_ptr<LocalFolderSource> Open(const std::filesystem::path& dir) { return Open(dir, Options{}); }

    std::wstring FormatName() const override { return {}; }
    Capabilities Caps() const override { return {}; }
    const std::vector<Entry>& Entries() const override { return entries_; }
    void ReadEntry(uint32_t index, ByteSink& sink, const ProgressFn& progress = {}) override;

    const std::filesystem::path& Folder() const { return dir_; }
    std::filesystem::path PathOf(uint32_t index) const { return dir_ / entries_.at(index).path; }
    // The content is not on this PC (OneDrive and other cloud files): reading it downloads the file, so nothing reads it unasked
    static bool OnlineOnly(uint32_t attributes);
    // The same names, sizes, times and attributes in the same order
    bool SameList(const LocalFolderSource& other) const;

private:
    std::filesystem::path dir_;
    std::vector<Entry> entries_;
};

// The folder above; empty for the root of a drive or of a network share.
std::filesystem::path FolderAbove(const std::filesystem::path& dir);
// `path` is `folder` or somewhere below it (names are compared without case).
bool IsSameOrBelow(const std::filesystem::path& path, const std::filesystem::path& folder);
// The path somebody typed or pasted: quotes and spaces around it go, %VARIABLES% are filled in, and a relative path starts at `folder`.
// Empty when there is nothing left.
std::filesystem::path PathFromInput(std::wstring text, const std::filesystem::path& folder);

// What the previews read from: the source of the options when there is one (a folder), otherwise the archive is opened.
std::shared_ptr<IFileSource> OpenForReading(const std::filesystem::path& file, const OpenOptions& options);

}  // namespace lycan
