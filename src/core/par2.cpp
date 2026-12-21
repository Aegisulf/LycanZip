// PAR2 recovery data through par2cmdline-turbo (par2.exe, a separate process): see lycan/par2.h
#include "lycan/par2.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cwctype>
#include <regex>
#include <set>

#include "lycan/diag.h"
#include "lycan/error.h"

namespace fs = std::filesystem;

namespace lycan {

namespace {

bool SameText(const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }

// One argument of a Windows command line (the rules of CommandLineToArgvW: backslashes only matter in front of a quote)
std::wstring Quote(const std::wstring& a) {
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') { ++slashes; continue; }
        out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        out += c;
    }
    out.append(slashes * 2, L'\\');
    return out + L"\"";
}

// A folder as an argument: no trailing separator ("C:\" becomes "C:\.")
std::wstring DirArg(const fs::path& dir) {
    std::wstring s = dir.wstring();
    while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    if (!s.empty() && (s.back() == L'\\' || s.back() == L'/')) s += L'.';
    return s;
}

enum class Op { Create, Verify, Repair };

// Reads par2's output (UTF-8, progress lines end in CR, the others in CR LF) and turns it into one progress value and the numbers of the report.
class OutputParser {
public:
    OutputParser(Op op, const ProgressFn& progress) : op_(op), progress_(progress) {}

    // false = the caller wants to stop
    bool Feed(const char* data, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            const char c = data[i];
            if (c == '\r' || c == '\n') {
                if (!line_.empty() && !Line(WideFromUtf8(line_))) return false;
                line_.clear();
            } else if (line_.size() < 4096) {
                line_ += c;
            }
        }
        return true;
    }
    void Finish() { if (!line_.empty()) Line(WideFromUtf8(line_)); line_.clear(); }

    std::wstring LastLines() const {   // for an error message: what par2 said last
        std::wstring s;
        for (auto& l : last_) s += (s.empty() ? L"" : L" ") + l;
        return s;
    }
    uint32_t blocksMissing = 0, blocksNeeded = 0;

private:
    bool Line(const std::wstring& l) {
        static const std::wregex percent(LR"(^(\w+): (\d+(?:\.\d+)?)%)");
        static const std::wregex files(LR"(^There are (\d+) recoverable files)");
        static const std::wregex have(LR"(^You have (\d+) out of (\d+) data blocks available)");
        static const std::wregex need(LR"(^You need (\d+) more recovery blocks)");
        std::wsmatch m;
        if (std::regex_search(l, m, percent)) return Percent(m[1].str(), std::wcstod(m[2].str().c_str(), nullptr));
        last_.push_back(l);
        if (last_.size() > 2) last_.erase(last_.begin());
        if (std::regex_search(l, m, files)) fileCount_ = std::max(1u, static_cast<unsigned>(std::wcstoul(m[1].str().c_str(), nullptr, 10)));
        else if (std::regex_search(l, m, have)) {
            const auto got = std::wcstoul(m[1].str().c_str(), nullptr, 10), all = std::wcstoul(m[2].str().c_str(), nullptr, 10);
            blocksMissing = all > got ? static_cast<uint32_t>(all - got) : 0;
        } else if (std::regex_search(l, m, need)) blocksNeeded = static_cast<uint32_t>(std::wcstoul(m[1].str().c_str(), nullptr, 10));
        else if (l.rfind(L"Opening: ", 0) == 0) ++opened_;
        else if (l.rfind(L"Verifying repaired files", 0) == 0) { stage_ = 2; opened_ = 0; }
        else if (l.rfind(L"Target: ", 0) == 0) return Report(StageValue(1.0, true));   // a file is done
        return true;
    }

    bool Percent(const std::wstring& phase, double pct) {
        pct = std::clamp(pct / 100.0, 0.0, 1.0);
        if (op_ == Op::Create) return phase == L"Processing" ? Report(pct) : true;
        if (phase == L"Repairing") { stage_ = 1; return Report(StageValue(pct, false)); }
        if (phase == L"Scanning") return Report(StageValue(pct, true));
        return true;   // Loading, Constructing, Solving: short
    }

    // The part of the whole operation: verify = scanning; repair = scanning 0-30 %, repairing 30-85 %, scanning again 85-100 %
    double StageValue(double pct, bool scanning) const {
        double within = pct;
        if (scanning) within = (std::max(1u, opened_) - 1 + pct) / fileCount_;   // the files are scanned one after the other
        if (op_ == Op::Verify) return within;
        static const double from[] = {0.0, 0.30, 0.85}, to[] = {0.30, 0.85, 1.0};
        return from[stage_] + (to[stage_] - from[stage_]) * std::clamp(within, 0.0, 1.0);
    }

    bool Report(double value) {
        const auto v = static_cast<uint64_t>(std::clamp(value, 0.0, 1.0) * 1000);
        if (v < reported_) return true;   // never backwards (par2 scans with several threads, the lines interleave)
        reported_ = v;
        return progress_ ? progress_(v, 1000) : true;
    }

    Op op_;
    const ProgressFn& progress_;
    std::string line_;
    std::vector<std::wstring> last_;
    unsigned fileCount_ = 1, opened_ = 0, stage_ = 0;
    uint64_t reported_ = 0;
};

// Runs par2.exe and returns its exit code. Throws a cancel error when the progress function says stop.
int Run(const std::vector<std::wstring>& args, OutputParser& parser, TaskPriority priority) {
    const fs::path exe = Par2Exe();
    std::wstring cmd = Quote(exe.wstring());
    for (auto& a : args) cmd += L" " + Quote(a);
    diag::Info(L"par2: {}", cmd);

    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &sa, 0))
        throw Error(HRESULT_FROM_WIN32(GetLastError()), Message::Make(L"core.par2_cannot_start", std::to_wstring(GetLastError())));
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);

    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<char> attrBuf(attrSize);
    auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
    InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize);
    UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &writeEnd, sizeof writeEnd, nullptr, nullptr);   // only the pipe is inherited

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdOutput = si.StartupInfo.hStdError = writeEnd;
    si.lpAttributeList = attrs;
    DWORD flags = CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT;
    if (priority == TaskPriority::BelowNormal) flags |= BELOW_NORMAL_PRIORITY_CLASS;
    else if (priority == TaskPriority::Background) flags |= IDLE_PRIORITY_CLASS;
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, flags, nullptr, nullptr, &si.StartupInfo, &pi);
    const DWORD err = GetLastError();
    DeleteProcThreadAttributeList(attrs);
    CloseHandle(writeEnd);
    if (!ok) {
        CloseHandle(readEnd);
        throw Error(HRESULT_FROM_WIN32(err), Message::Make(L"core.par2_cannot_start", std::to_wstring(err)));
    }
    // par2 ends with us: a job that kills what is in it when its last handle closes (also when this process crashes)
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof info);
        AssignProcessToJobObject(job, pi.hProcess);
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    // shortcut: cancel is noticed when par2 next writes a line (several a second while it works); a watcher thread would be needed for a silent phase.
    // A paused task blocks in the progress function, par2 fills the pipe and waits: that is the pause.
    bool cancelled = false;
    char buf[4096];
    DWORD got = 0;
    while (ReadFile(readEnd, buf, sizeof buf, &got, nullptr) && got) {
        if (!parser.Feed(buf, got)) { cancelled = true; TerminateProcess(pi.hProcess, 1); break; }
    }
    parser.Finish();
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(readEnd);
    if (job) CloseHandle(job);
    if (cancelled) throw Error(E_ABORT, "cancelled");
    diag::Info(L"par2: exit code {}", code);
    return static_cast<int>(code);
}

[[noreturn]] void Fail(int code, const OutputParser& p, const fs::path& par2File) {
    if (code == 4) throw Error(E_FAIL, Message::Make(L"core.par2_bad_file", par2File.wstring()));   // "insufficient critical data"
    throw Error(E_FAIL, Message::Make(L"core.par2_failed", std::to_wstring(code), p.LastLines()));
}

std::set<std::wstring> Names(const fs::path& dir) {
    std::set<std::wstring> out;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(dir, ec)) out.insert(e.path().filename().wstring());
    return out;
}

// "name.par2" and "name.volNNN+MM.par2" of the set whose index file is par2File
bool InSet(const std::wstring& file, const std::wstring& stem) {
    if (file.size() < 5 || !SameText(file.substr(file.size() - 5), L".par2")) return false;
    const std::wstring base = file.substr(0, file.size() - 5);
    if (SameText(base, stem)) return true;
    return base.size() > stem.size() + 4 && SameText(base.substr(0, stem.size()), stem) && SameText(base.substr(stem.size(), 4), L".vol");
}

bool Recycle(const fs::path& p) {
    std::wstring from = p.wstring();
    from.push_back(L'\0');   // a list ending in two NULs
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

}  // namespace

fs::path Par2Exe() {
    fs::path exe;
    if (const wchar_t* env = _wgetenv(L"LYCAN_PAR2_EXE"); env && *env) exe = env;
    else {
        wchar_t self[MAX_PATH * 2];
        const DWORD n = GetModuleFileNameW(nullptr, self, static_cast<DWORD>(std::size(self)));
        exe = fs::path(std::wstring(self, n)).parent_path() / L"par2.exe";
    }
    std::error_code ec;
    if (!fs::is_regular_file(exe, ec)) throw Error(HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), Message::Make(L"core.par2_tool_missing", exe.wstring()));
    return exe;
}

Par2Result Par2Create(const fs::path& par2File, const std::vector<fs::path>& files, const Par2Options& opt) {
    const fs::path dir = par2File.parent_path();
    if (files.empty()) throw Error(E_INVALIDARG, "Par2Create: no files");
    for (auto& f : files)
        if (!SameText(f.parent_path().lexically_normal().wstring(), dir.lexically_normal().wstring()))
            throw Error(E_INVALIDARG, "Par2Create: the files must be in the folder of the recovery file");

    // a hidden scratch folder next to the archive (same volume: the files are moved in at the end, not copied)
    const fs::path scratch = dir / (L".lycanzip-par2-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    fs::create_directory(scratch);
    SetFileAttributesW(scratch.c_str(), FILE_ATTRIBUTE_HIDDEN);
    struct Cleanup {
        fs::path p;
        ~Cleanup() { std::error_code ec; fs::remove_all(p, ec); }
    } cleanup{scratch};

    std::vector<std::wstring> args = {L"c", L"-r" + std::to_wstring(std::clamp(opt.redundancy, 1u, 100u)), L"-n1", L"-B", DirArg(dir), L"--",
                                      (scratch / par2File.filename()).wstring()};
    for (auto& f : files) args.push_back(f.wstring());
    OutputParser parser(Op::Create, opt.progress);
    const int code = Run(args, parser, opt.priority);
    if (code != 0) Fail(code, parser, par2File);

    // replace the old set: recovery data of an older version of the files is of no use
    const std::wstring stem = par2File.stem().wstring();
    for (auto& name : Names(dir))
        if (InSet(name, stem)) fs::remove(dir / name);
    // One file to keep with the archive: the volume file also holds every critical packet of the index file, so it alone, named
    // "<par2File>", is a complete set (par2cmdline-turbo and MultiPar verify and repair with it, tried 2026-12-21)
    for (auto& name : Names(scratch))
        if (_wcsicmp(name.c_str(), par2File.filename().c_str()) != 0) fs::rename(scratch / name, par2File);
    Par2Result r;
    r.created.push_back(par2File);
    return r;
}

Par2Result Par2Verify(const fs::path& par2File, const Par2Options& opt) {
    OutputParser parser(Op::Verify, opt.progress);
    const int code = Run({L"v", L"--", par2File.wstring()}, parser, opt.priority);
    if (code > 2) Fail(code, parser, par2File);
    Par2Result r;
    r.status = code == 0 ? Par2Status::Ok : code == 1 ? Par2Status::Repairable : Par2Status::NotRepairable;
    r.blocksMissing = parser.blocksMissing;
    r.blocksNeeded = parser.blocksNeeded;
    return r;
}

Par2Result Par2Repair(const fs::path& par2File, const Par2Options& opt, const std::vector<fs::path>& extra) {
    const fs::path dir = par2File.parent_path();
    const auto before = Names(dir);
    std::vector<std::wstring> args = {L"r", L"--", par2File.wstring()};
    for (auto& f : extra) args.push_back(f.wstring());
    OutputParser parser(Op::Repair, opt.progress);
    static const std::wregex backup(LR"(^(.+)\.\d+$)");
    // par2 renames a damaged file to "<file>.1" and then writes "<file>" anew: stopped half way (cancel, error) that would leave a
    // half-written file in place of the user's. Undo it: the backups go back, the files par2 began to write for the set go.
    auto rollBack = [&] {
        const std::wstring base = par2File.stem().wstring();   // "name.7z" of "name.7z.par2": the files of the set start with it
        std::error_code ec;
        for (auto& name : Names(dir)) {
            std::wsmatch m;
            if (before.count(name)) continue;
            if (std::regex_match(name, m, backup) && before.count(m[1].str())) {
                fs::remove(dir / m[1].str(), ec);
                fs::rename(dir / name, dir / m[1].str(), ec);
            } else if (_wcsnicmp(name.c_str(), base.c_str(), base.size()) == 0 && !IsPar2File(dir / name)) {
                fs::remove(dir / name, ec);   // a missing file par2 began to make again
            }
        }
    };
    int code = 0;
    try {
        code = Run(args, parser, opt.priority);
    } catch (...) {
        rollBack();
        throw;
    }
    if (code != 0 && code != 2) { rollBack(); Fail(code, parser, par2File); }
    Par2Result r;
    r.status = code == 0 ? Par2Status::Ok : Par2Status::NotRepairable;
    r.blocksMissing = parser.blocksMissing;
    r.blocksNeeded = parser.blocksNeeded;
    if (code != 0) return r;

    // the backups par2 made: a new "<file>.<number>" next to a file that was there before
    Par2Backups mode = opt.backups;
    if (const wchar_t* keep = _wgetenv(L"LYCAN_TEST_PAR2_KEEP_BACKUP"); keep && *keep == L'1' && mode == Par2Backups::Recycle) mode = Par2Backups::Keep;   // tests: not into the user's Recycle Bin
    for (auto& name : Names(dir)) {
        std::wsmatch m;
        if (before.count(name) || !std::regex_match(name, m, backup) || !before.count(m[1].str())) continue;
        const fs::path p = dir / name;
        std::error_code ec;
        bool gone = false;
        if (mode == Par2Backups::Recycle) gone = Recycle(p);
        else if (mode == Par2Backups::Delete) gone = fs::remove(p, ec);
        if (!gone) r.backups.push_back(p);
    }
    return r;
}

namespace {
bool IsNumberedVolume(const std::wstring& name) {   // "name.7z.001"
    return name.size() > 4 && name[name.size() - 4] == L'.' && std::all_of(name.end() - 3, name.end(), [](wchar_t c) { return std::iswdigit(c) != 0; });
}
}  // namespace

fs::path Par2PathFor(const fs::path& archive) {
    const std::wstring name = archive.filename().wstring();
    if (IsNumberedVolume(name)) return archive.parent_path() / (name.substr(0, name.size() - 4) + L".par2");
    fs::path p = archive;
    return p += L".par2";
}

fs::path FindPar2For(const fs::path& archive) {
    std::error_code ec;
    fs::path p = archive;
    p += L".par2";
    if (fs::is_regular_file(p, ec)) return p;
    if (IsNumberedVolume(archive.filename().wstring()) && fs::is_regular_file(p = Par2PathFor(archive), ec)) return p;
    return {};
}

bool IsPar2File(const fs::path& file) { return _wcsicmp(file.extension().c_str(), L".par2") == 0; }

fs::path Par2MainFile(const fs::path& par2File) {
    const std::wstring stem = par2File.stem().wstring();   // "name.zip.vol000+01"
    const size_t dot = stem.rfind(L".vol");
    if (dot == std::wstring::npos || stem.find(L'+', dot) == std::wstring::npos) return par2File;
    fs::path main = par2File.parent_path() / (stem.substr(0, dot) + L".par2");
    std::error_code ec;
    return fs::is_regular_file(main, ec) ? main : par2File;
}

}  // namespace lycan
