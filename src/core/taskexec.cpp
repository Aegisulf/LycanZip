#include "lycan/taskexec.h"

#include "lycan/archive_source.h"
#include "lycan/error.h"

namespace lycan {
namespace {

// PAR2 recovery data made in the same task, after the new archive (compress, repack): the archive is the first 95 % of the
// progress, par2 the rest (par2 is fast next to compression)
class Par2Step {
public:
    Par2Step(const TaskSpec& spec, const ProgressFn& progress) : spec_(spec), progress_(progress) {}

    ProgressFn ArchiveProgress() {
        if (!spec_.par2Redundancy) return progress_;
        return [this](uint64_t done, uint64_t total) {
            whole_ = total + total / 19;
            return progress_(done, whole_);
        };
    }

    void Run(const std::vector<std::filesystem::path>& outputs, std::vector<std::filesystem::path>& made, Message& error) {
        if (!spec_.par2Redundancy || outputs.empty()) return;
        Par2Options po;
        po.redundancy = spec_.par2Redundancy;
        po.priority = spec_.priority;
        po.progress = [this](uint64_t done, uint64_t total) {
            const uint64_t w = whole_ ? whole_ : 1000, from = w - w / 20;
            return progress_(from + (total ? (w - from) * done / total : 0), w);
        };
        try {
            made = Par2Create(Par2PathFor(outputs[0]), outputs, po).created;
        } catch (const Error& e) {
            if (e.cancelled()) {   // a cancelled task leaves nothing behind: the archive goes too
                std::error_code ec;
                for (auto& o : outputs) std::filesystem::remove(o, ec);
                throw;
            }
            error = e.message();   // the archive is fine; the task row says what went wrong
        }
    }

private:
    const TaskSpec& spec_;
    const ProgressFn& progress_;
    uint64_t whole_ = 0;
};

class InProcessExecutor final : public TaskExecutor {
public:
    TaskResult Execute(const TaskSpec& spec, const ProgressFn& progress, TaskControl&) override {
        TaskResult r;
        switch (spec.kind) {
            case TaskKind::Extract: {
                OpenOptions oo = spec.openOptions;
                oo.progress = progress;
                auto src = ArchiveSource::Open(spec.archive, oo);
                ExtractOptions eo = spec.extractOptions;
                eo.progress = progress;
                r.extract = ExtractTo(*src, spec.dest, eo, spec.indices);
                if (!r.extract.ok()) { r.state = TaskState::Failed; r.error = Message::Make(L"core.task_extract_failed"); }
                break;
            }
            case TaskKind::Test: {
                OpenOptions oo = spec.openOptions;
                oo.progress = progress;
                auto src = ArchiveSource::Open(spec.archive, oo);
                // 7-Zip native test mode: one pass over the archive (per-entry ReadEntry is O(n^2) for solid archives)
                ExtractOptions to;
                to.progress = progress;
                to.password = spec.openOptions.password;
                TestReport trep = TestArchive(*src, to);
                for (auto& m : trep.errors) r.extract.errors.push_back(m);
                r.extract.warnings = trep.warnings;
                r.extract.files = trep.files;
                r.extract.wrongPassword = trep.wrongPassword;
                if (!trep.errors.empty()) { r.state = TaskState::Failed; r.error = Message::Make(L"core.task_test_failed"); }
                break;
            }
            case TaskKind::Compress: {
                Par2Step par(spec, progress);
                CompressOptions co = spec.compressOptions;
                co.progress = par.ArchiveProgress();
                r.compress = CreateArchive(spec.output, spec.inputs, co);
                if (!r.compress.ok()) { r.state = TaskState::Failed; r.error = Message::Make(L"core.task_unreadable"); }
                else par.Run(r.compress.outputs, r.compress.par2Files, r.compress.par2Error);
                break;
            }
            case TaskKind::Par2: {
                Par2Options po;
                po.progress = progress;
                po.priority = spec.priority;
                r.par2 = spec.par2Repair ? Par2Repair(spec.archive, po) : Par2Verify(spec.archive, po);
                if (r.par2.status == Par2Status::Repairable) { r.state = TaskState::Failed; r.error = Message::Make(L"core.par2_repairable"); }
                else if (r.par2.status == Par2Status::NotRepairable) {
                    r.state = TaskState::Failed;
                    r.error = Message::Make(L"core.par2_not_repairable", std::to_wstring(r.par2.blocksNeeded));
                }
                break;
            }
            case TaskKind::Scan: {
                OpenOptions oo = spec.openOptions;
                oo.progress = progress;
                auto src = ArchiveSource::Open(spec.archive, oo);
                ScanOptions so;
                so.password = spec.openOptions.password;
                so.progress = progress;
                r.scan = ScanArchive(*src, so);
                if (r.scan.amsiHr != 0) { r.state = TaskState::Failed; r.error = Message::Make(L"core.task_no_amsi"); }
                else if (r.scan.Found()) { r.state = TaskState::Failed; r.error = Message::Make(L"core.task_threat_found"); }
                break;
            }
            case TaskKind::Hash: {
                HashOptions ho;
                ho.algos = spec.hashAlgos;
                ho.progress = progress;
                ho.password = spec.openOptions.password;
                if (spec.archive.empty()) {
                    r.hash = HashFiles(spec.inputs, ho);
                } else {
                    OpenOptions oo = spec.openOptions;
                    oo.progress = progress;
                    auto src = ArchiveSource::Open(spec.archive, oo);
                    r.hash = HashEntries(*src, spec.indices, ho);
                }
                if (r.hash.failed) { r.state = TaskState::Failed; r.error = Message::Make(L"core.task_hash_failed"); }
                break;
            }
            case TaskKind::Update: {
                UpdateOptions uo = spec.updateOptions;
                uo.progress = progress;
                r.update = UpdateArchive(spec.archive, spec.updateOps, uo);
                if (!r.update.ok()) { r.state = TaskState::Failed; r.error = Message::Make(L"core.task_unreadable"); }
                break;
            }
            case TaskKind::Repack: {
                RepackOptions ro;
                ro.compress = spec.compressOptions;
                ro.open = spec.openOptions;
                ro.inPlace = spec.repackInPlace;
                ro.skipDamaged = spec.repackSkipDamaged;
                ro.test = spec.repackTest;
                ro.stripJunk = spec.repackStripJunk;
                ro.unwrapSingleDir = spec.repackUnwrapSingleDir;
                ro.scratch = spec.openOptions.tempDir;
                Par2Step par(spec, progress);
                ro.progress = par.ArchiveProgress();
                r.repack = RepackArchive(spec.archive, spec.output, ro);
                if (!r.repack.ok()) { r.state = TaskState::Failed; r.error = Message::Make(L"core.task_test_failed"); }
                else par.Run(r.repack.outputs, r.repack.par2Files, r.repack.par2Error);
                break;
            }
        }
        return r;
    }
};

}  // namespace

std::shared_ptr<TaskExecutor> MakeInProcessExecutor() { return std::make_shared<InProcessExecutor>(); }

}  // namespace lycan
