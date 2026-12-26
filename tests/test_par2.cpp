// PAR2 recovery data (par2.h) with the real par2.exe next to the test: create / verify / repair in a folder whose name is not in
// the ANSI code page, the progress, cancel (nothing left behind), what is left of the backups, a set that is replaced, a missing
// volume, a file that is not PAR2, a missing tool, FindPar2For.
#include "no_dialogs.h"
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <random>

#include "lycan/error.h"
#include "lycan/par2.h"
#include "lycan/taskqueue.h"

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

static std::string Random(size_t bytes, unsigned seed) {
    std::mt19937_64 rng(seed);
    std::string s(bytes, 0);
    for (size_t i = 0; i + 8 <= bytes; i += 8) { uint64_t v = rng(); memcpy(&s[i], &v, 8); }
    return s;
}
static void Write(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary).write(s.data(), static_cast<std::streamsize>(s.size())); }
static std::string Read(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}
static void Damage(const fs::path& p, size_t at, size_t n) {
    std::fstream f(p, std::ios::binary | std::ios::in | std::ios::out);
    f.seekp(static_cast<std::streamoff>(at));
    const std::string zeros(n, '\0');
    f.write(zeros.data(), static_cast<std::streamsize>(n));
}
static size_t Count(const fs::path& dir, const std::wstring& suffix) {
    size_t n = 0;
    for (auto& e : fs::directory_iterator(dir)) {
        const auto name = e.path().filename().wstring();
        if (name.size() >= suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0) ++n;
    }
    return n;
}

int main() {
    const fs::path root = fs::temp_directory_path() / (L"lycan_test_par2_" + std::to_wstring(GetCurrentProcessId()));
    const fs::path dir = root / L"修復 é 한";   // é and 한 are not in the ANSI code page of a Chinese Windows
    fs::create_directories(dir);
    const fs::path arc = dir / L"壓縮檔 a.7z";
    const std::string data = Random(3 << 20, 1);
    Write(arc, data);
    const fs::path par = dir / L"壓縮檔 a.7z.par2";

    // create: one file, progress goes up to the end and never back, no scratch folder left
    {
        uint64_t last = 0, calls = 0;
        bool backwards = false;
        Par2Options o;
        o.progress = [&](uint64_t done, uint64_t total) {
            if (done < last || total != 1000) backwards = true;
            last = done;
            ++calls;
            return true;
        };
        auto r = Par2Create(par, {arc}, o);
        EXPECT(r.status == Par2Status::Ok);
        EXPECT(r.created.size() == 1);
        EXPECT(fs::exists(par));
        EXPECT(calls > 0 && last == 1000 && !backwards);
        EXPECT(Count(dir, L".par2") == 1);
        size_t entries = 0;
        for (auto& e : fs::directory_iterator(dir)) { (void)e; ++entries; }
        EXPECT(entries == 2);   // the archive and its .par2 file, no scratch folder
    }
    EXPECT(FindPar2For(arc) == par);

    // verify: fine; damaged a little: repairable
    EXPECT(Par2Verify(par, {}).status == Par2Status::Ok);
    Damage(arc, 100000, 50000);
    {
        uint64_t last = 0;
        Par2Options o;
        o.progress = [&](uint64_t done, uint64_t) { last = done; return true; };
        auto r = Par2Verify(par, o);
        EXPECT(r.status == Par2Status::Repairable);
        EXPECT(r.blocksMissing > 0);
        EXPECT(last == 1000);
    }

    // repair, the backup deleted
    {
        Par2Options o;
        o.backups = Par2Backups::Delete;
        auto r = Par2Repair(par, o);
        EXPECT(r.status == Par2Status::Ok);
        EXPECT(Read(arc) == data);
        EXPECT(r.backups.empty());
        EXPECT(!fs::exists(dir / L"壓縮檔 a.7z.1"));
    }
    // repair, the backup kept and reported
    Damage(arc, 0, 20000);
    {
        Par2Options o;
        o.backups = Par2Backups::Keep;
        auto r = Par2Repair(par, o);
        EXPECT(r.status == Par2Status::Ok);
        EXPECT(Read(arc) == data);
        EXPECT(r.backups.size() == 1 && r.backups[0].filename() == L"壓縮檔 a.7z.1");
        fs::remove(dir / L"壓縮檔 a.7z.1");
    }
    // a repair cancelled half way (par2 has renamed the file to name.1 and is writing name again): the damaged file is put back
    Damage(arc, 0, 20000);
    {
        const std::string damaged = Read(arc);
        Par2Options o;
        bool sawRename = false;
        o.progress = [&](uint64_t done, uint64_t) {
            sawRename = sawRename || fs::exists(dir / L"壓縮檔 a.7z.1");
            return done < 900;
        };
        bool cancelled = false;
        try { Par2Repair(par, o); } catch (const Error& e) { cancelled = e.cancelled(); }
        EXPECT(cancelled);
        EXPECT(sawRename);   // the cancel came while the repair was writing, so the roll-back had something to undo
        EXPECT(Read(arc) == damaged);
        EXPECT(!fs::exists(dir / L"壓縮檔 a.7z.1"));
        Par2Options keep;
        keep.backups = Par2Backups::Keep;
        EXPECT(Par2Repair(par, keep).status == Par2Status::Ok && Read(arc) == data);   // and it can still be repaired
        fs::remove(dir / L"壓縮檔 a.7z.1");
    }
    // too much damage: not repairable, and says how much is missing
    Damage(arc, 0, 1 << 20);
    {
        auto r = Par2Verify(par, {});
        EXPECT(r.status == Par2Status::NotRepairable);
        EXPECT(r.blocksNeeded > 0);
        EXPECT(Par2Repair(par, {}).status == Par2Status::NotRepairable);
    }

    // create again with another redundancy: the old set is replaced, also an older two-file set (index plus volume file)
    Write(arc, data);
    Write(dir / L"壓縮檔 a.7z.vol000+05.par2", "old");
    {
        Par2Options o;
        o.redundancy = 30;
        auto r = Par2Create(par, {arc}, o);
        EXPECT(r.created.size() == 1);
        EXPECT(Count(dir, L".par2") == 1);
    }

    // cancel: an error that says cancelled, nothing left behind
    fs::remove(par);
    for (auto& e : fs::directory_iterator(dir)) if (e.path().extension() == L".par2") fs::remove(e.path());
    {
        Par2Options o;
        o.progress = [](uint64_t, uint64_t) { return false; };
        bool cancelled = false;
        try { Par2Create(par, {arc}, o); } catch (const Error& e) { cancelled = e.cancelled(); }
        EXPECT(cancelled);
        size_t entries = 0;
        for (auto& e : fs::directory_iterator(dir)) { (void)e; ++entries; }
        EXPECT(entries == 1);
    }

    // volumes: one missing comes back
    {
        const fs::path vdir = root / L"分卷";
        fs::create_directories(vdir);
        std::vector<fs::path> vols;
        for (int i = 1; i <= 3; ++i) {
            vols.push_back(vdir / (L"v.7z.00" + std::to_wstring(i)));
            Write(vols.back(), Random(1 << 20, 10 + i));
        }
        const std::string second = Read(vols[1]);
        Par2Options o;
        o.redundancy = 40;
        Par2Create(vdir / L"v.7z.par2", vols, o);
        EXPECT(FindPar2For(vols[0]) == vdir / L"v.7z.par2");
        fs::remove(vols[1]);
        EXPECT(Par2Verify(vdir / L"v.7z.par2", {}).status == Par2Status::Repairable);
        o.backups = Par2Backups::Delete;
        EXPECT(Par2Repair(vdir / L"v.7z.par2", o).status == Par2Status::Ok);
        EXPECT(Read(vols[1]) == second);
        // a renamed volume is recognized and renamed back
        fs::rename(vols[2], vdir / L"renamed.bin");
        EXPECT(Par2Repair(vdir / L"v.7z.par2", o, {vdir / L"renamed.bin"}).status == Par2Status::Ok);
        EXPECT(fs::exists(vols[2]) && !fs::exists(vdir / L"renamed.bin"));
    }

    // the task queue: a compression that adds recovery data (in this process and in a worker process), then a check and a repair task
    _wputenv_s(L"LYCAN_TEST_PAR2_KEEP_BACKUP", L"1");   // the repair task would put the backup into the Recycle Bin
    for (const bool worker : {false, true}) {
        const fs::path qdir = root / (worker ? L"佇列 worker" : L"佇列");
        fs::create_directories(qdir);
        Write(qdir / L"a.bin", Random(512 << 10, 30));
        TaskQueue q(1, worker ? MakeProcessExecutor() : MakeInProcessExecutor());
        CompressOptions co;
        co.type = ArchiveType::SevenZip;
        co.level = 0;
        uint64_t last = 0, total = 0;
        q.SetListener([&](const TaskInfo& i) { if (i.kind == TaskKind::Compress && i.done >= last) { last = i.done; total = i.total; } });
        const fs::path out = qdir / L"x.7z";
        const uint64_t id = q.EnqueueCompress(out, {qdir / L"a.bin"}, co, 10);
        q.Wait(id);
        TaskInfo info;
        EXPECT(q.Get(id, info) && info.state == TaskState::Completed);
        EXPECT(info.compress.par2Files.size() == 1 && info.compress.par2Error.empty());
        EXPECT(fs::exists(qdir / L"x.7z.par2"));
        EXPECT(total > 0 && last == total);   // the progress reaches the end once, over both parts
        q.SetListener(nullptr);

        Damage(out, 200, 2000);
        const uint64_t v = q.EnqueuePar2(qdir / L"x.7z.par2", false);
        q.Wait(v);
        EXPECT(q.Get(v, info) && info.state == TaskState::Failed && info.par2.status == Par2Status::Repairable);
        EXPECT(info.error.English() == L"Damaged, but the recovery data can repair it");
        const uint64_t rid = q.EnqueuePar2(qdir / L"x.7z.par2", true);
        q.Wait(rid);
        EXPECT(q.Get(rid, info) && info.state == TaskState::Completed && info.par2.status == Par2Status::Ok);
        EXPECT(info.par2.backups.size() == 1 && fs::exists(qdir / L"x.7z.1"));
        fs::remove(qdir / L"x.7z.1");
        const uint64_t t = q.EnqueueTest(out);
        q.Wait(t);
        EXPECT(q.Get(t, info) && info.state == TaskState::Completed);
    }
    // a conversion adds recovery data too (split here: one set over all volumes); not with inPlace; cancelling in the PAR2 part leaves nothing
    for (const bool worker : {false, true}) {
        const fs::path cdir = root / (worker ? L"轉換 worker" : L"轉換");
        fs::create_directories(cdir);
        Write(cdir / L"a.bin", Random(2 << 20, 31));
        TaskQueue q(1, worker ? MakeProcessExecutor() : MakeInProcessExecutor());
        CompressOptions co;
        co.type = ArchiveType::Zip;
        co.level = 0;
        const uint64_t made = q.EnqueueCompress(cdir / L"a.zip", {cdir / L"a.bin"}, co);
        q.Wait(made);
        co.type = ArchiveType::SevenZip;
        co.volumeSize = 1 << 20;
        TaskInfo info;
        const uint64_t id = q.EnqueueRepack(cdir / L"a.zip", cdir / L"b.7z", co, {}, false, false, true, false, false, 10);
        q.Wait(id);
        EXPECT(q.Get(id, info) && info.state == TaskState::Completed && info.repack.tested);
        EXPECT(info.repack.outputs.size() == 3 && info.repack.par2Error.empty());
        EXPECT(info.repack.par2Files.size() == 1 && info.repack.par2Files[0] == cdir / L"b.7z.par2");
        EXPECT(Par2Verify(cdir / L"b.7z.par2", {}).status == Par2Status::Ok);

        co.volumeSize = 0;
        const uint64_t plain = q.EnqueueRepack(cdir / L"a.zip", cdir / L"c.7z", co, {}, false, false, true);
        q.Wait(plain);
        EXPECT(q.Get(plain, info) && info.state == TaskState::Completed && !fs::exists(cdir / L"c.7z.par2"));
        co.type = ArchiveType::Zip;
        const uint64_t inPlace = q.EnqueueRepack(cdir / L"a.zip", {}, co, {}, true, false, true, false, false, 10);
        q.Wait(inPlace);
        EXPECT(q.Get(inPlace, info) && info.state == TaskState::Completed && !fs::exists(cdir / L"a.zip.par2"));
    }
    {
        const fs::path cdir = root / L"轉換";
        TaskSpec spec;
        spec.kind = TaskKind::Repack;
        spec.archive = cdir / L"a.zip";
        spec.output = cdir / L"stop.7z";
        spec.compressOptions.type = ArchiveType::SevenZip;
        spec.compressOptions.level = 0;
        spec.repackTest = true;
        spec.par2Redundancy = 10;
        bool cancelled = false;
        TaskControl control;
        try {
            MakeInProcessExecutor()->Execute(spec, [](uint64_t done, uint64_t total) { return !total || done * 100 <= total * 96; }, control);
        } catch (const Error& e) { cancelled = e.cancelled(); }
        EXPECT(cancelled && !fs::exists(spec.output) && !fs::exists(cdir / L"stop.7z.par2") && fs::exists(spec.archive));
    }
    EXPECT(Par2PathFor(root / L"a.7z") == root / L"a.7z.par2");
    EXPECT(Par2PathFor(root / L"a.7z.001") == root / L"a.7z.par2");
    {   // the main file of a set, from one of its volumes (the right-click menu may get any of them)
        Write(dir / L"m.zip.par2", "x");
        Write(dir / L"m.zip.vol000+01.par2", "x");
        EXPECT(Par2MainFile(dir / L"m.zip.vol000+01.par2") == dir / L"m.zip.par2");
        EXPECT(Par2MainFile(dir / L"m.zip.par2") == dir / L"m.zip.par2");
        EXPECT(Par2MainFile(dir / L"n.zip.vol000+01.par2") == dir / L"n.zip.vol000+01.par2");   // no main file: the volume itself
        EXPECT(IsPar2File(dir / L"m.zip.vol000+01.PAR2") && !IsPar2File(dir / L"m.zip"));
    }

    // a file that is not PAR2
    {
        Write(dir / L"junk.par2", "not a par2 file");
        std::string what;
        try { Par2Verify(dir / L"junk.par2", {}); } catch (const Error& e) { what = e.what(); }
        EXPECT(what.find("isn't usable PAR2 recovery data") != std::string::npos);
    }
    // files from another folder are refused
    {
        bool refused = false;
        try { Par2Create(root / L"x.par2", {arc}, {}); } catch (const Error&) { refused = true; }
        EXPECT(refused);
    }
    // the tool is missing
    {
        _wputenv_s(L"LYCAN_PAR2_EXE", (root / L"nothing.exe").c_str());
        std::string what;
        try { Par2Verify(par, {}); } catch (const Error& e) { what = e.what(); }
        EXPECT(what.find("The PAR2 tool is missing") != std::string::npos);
        _wputenv_s(L"LYCAN_PAR2_EXE", L"");
    }
    EXPECT(FindPar2For(root / L"none.7z").empty());

    std::error_code ec;
    fs::remove_all(root, ec);
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("par2: ok");
    return 0;
}
