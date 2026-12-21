#pragma once
// PAR2 recovery data: an extra .par2 file next to an archive that can repair it when part of it is damaged or a volume is missing.
// The work is done by par2cmdline-turbo (GPL-2.0-or-later), shipped as par2.exe next to lycanzip-cli.exe and run as a separate
// process: LycanZip neither links nor contains its code. The pinned version and what its output looks like are in docs/TODO.md
// ("修復資料（PAR2）"). Every function blocks the calling thread; `progress` returning false stops par2 (cancel, lycan::Error
// with cancelled()).
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "lycan/taskpriority.h"
#include "lycan/vfs.h"

namespace lycan {

// par2.exe next to the executable of this process; LYCAN_PAR2_EXE overrides it (tests). Throws lycan::Error
// (core.par2_tool_missing) when the file is not there.
std::filesystem::path Par2Exe();

// What became of the backups par2 leaves after a repair (the damaged file renamed to "<name>.1")
enum class Par2Backups { Recycle, Delete, Keep };

struct Par2Options {
    ProgressFn progress;                          // done / total in thousandths of the whole operation
    TaskPriority priority = TaskPriority::Normal;
    unsigned redundancy = 10;                     // create: per cent of the data (1 - 100)
    Par2Backups backups = Par2Backups::Recycle;   // repair
};

enum class Par2Status {
    Ok,              // create: made; verify: everything is correct; repair: repaired (or nothing needed repairing)
    Repairable,      // verify: damaged or missing, and the recovery data is enough
    NotRepairable,   // verify / repair: damaged or missing, and the recovery data is not enough
};

struct Par2Result {
    Par2Status status = Par2Status::Ok;
    uint32_t blocksMissing = 0;      // verify / repair: data blocks that are damaged or missing
    uint32_t blocksNeeded = 0;       // NotRepairable: how many more recovery blocks it would take
    std::vector<std::filesystem::path> created;   // create: the .par2 files
    std::vector<std::filesystem::path> backups;   // repair: the backups that were kept (Par2Backups::Keep, or recycling failed)
};

// Makes "<par2File>" for `files`: one file that holds the whole set (the recovery blocks too). Every file and par2File must be in the same folder.
// An existing set of the same name is replaced (it belongs to an older version of the data). The files are written to a
// scratch folder first and moved in at the end, so a cancelled or failed run leaves nothing behind.
Par2Result Par2Create(const std::filesystem::path& par2File, const std::vector<std::filesystem::path>& files, const Par2Options& opt);
// Checks the files that par2File describes (in its folder).
Par2Result Par2Verify(const std::filesystem::path& par2File, const Par2Options& opt);
// Repairs them. `extra` are files par2 should also look at (a volume that was renamed: par2 recognizes it and renames it back).
Par2Result Par2Repair(const std::filesystem::path& par2File, const Par2Options& opt, const std::vector<std::filesystem::path>& extra = {});

// The name of the recovery file for an archive: "<file>.par2", for a volume "name.7z.001" "name.7z.par2" (one set for all the volumes)
std::filesystem::path Par2PathFor(const std::filesystem::path& archive);
// The recovery file of an archive, or empty: "<archive>.par2", or for a volume "name.7z.001" also "name.7z.par2".
std::filesystem::path FindPar2For(const std::filesystem::path& archive);
// A .par2 file (the main file of a set or one of its "name.vol000+01.par2" volumes)
bool IsPar2File(const std::filesystem::path& file);
// The main file of the set a .par2 file belongs to ("name.zip.vol000+01.par2" -> "name.zip.par2" when it exists), else the file itself
std::filesystem::path Par2MainFile(const std::filesystem::path& par2File);

}  // namespace lycan
