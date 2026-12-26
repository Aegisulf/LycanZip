#include "lycan/fileops.h"

#include <shellapi.h>
#include <shlobj_core.h>
#include <shobjidl_core.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>

#include "lycan/diag.h"
#include "lycan/localfolder.h"

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

namespace lycan {
namespace {

bool SamePath(const fs::path& a, const fs::path& b) { return IsSameOrBelow(a, b) && IsSameOrBelow(b, a); }

bool Exists(const fs::path& p) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(p, ec));
}

HRESULT ItemOf(const fs::path& p, ComPtr<IShellItem>& out) {
    fs::path clean = p.lexically_normal();   // ("x\." is refused)
    return SHCreateItemFromParsingName(clean.c_str(), nullptr, IID_PPV_ARGS(&out));
}

// Collects what the new items are called: a copy next to its original, or a name chosen in the question of Windows, differs from the old one
class Sink : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IFileOperationProgressSink> {
public:
    fs::path into;
    std::vector<fs::path> created;

    IFACEMETHODIMP StartOperations() override { return S_OK; }
    IFACEMETHODIMP FinishOperations(HRESULT) override { return S_OK; }
    IFACEMETHODIMP PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT hr, IShellItem* now) override { return Add(hr, now); }
    IFACEMETHODIMP PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT hr, IShellItem* now) override { return Add(hr, now); }
    IFACEMETHODIMP PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT hr, IShellItem* now) override { return Add(hr, now); }
    IFACEMETHODIMP PreDeleteItem(DWORD, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PostDeleteItem(DWORD, IShellItem*, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT hr, IShellItem* now) override { return Add(hr, now); }
    IFACEMETHODIMP UpdateProgress(UINT, UINT) override { return S_OK; }
    IFACEMETHODIMP ResetTimer() override { return S_OK; }
    IFACEMETHODIMP PauseTimer() override { return S_OK; }
    IFACEMETHODIMP ResumeTimer() override { return S_OK; }

private:
    HRESULT Add(HRESULT hr, IShellItem* now) {
        PWSTR name = nullptr;
        if (SUCCEEDED(hr) && now && SUCCEEDED(now->GetDisplayName(SIGDN_FILESYSPATH, &name))) {
            const fs::path p = name;
            CoTaskMemFree(name);
            // (the files inside a folder are reported as well)
            if (SamePath(p.parent_path(), into) && std::find(created.begin(), created.end(), p) == created.end()) created.push_back(p);
        }
        return S_OK;
    }
};

HRESULT Queue(IFileOperation* op, const FileOp& what) {
    ComPtr<IShellItem> into;
    if (!what.into.empty())
        if (const HRESULT hr = ItemOf(what.into, into); FAILED(hr)) return hr;
    if (what.kind == FileOpKind::NewFolder) return op->NewItem(into.Get(), FILE_ATTRIBUTE_DIRECTORY, what.name.c_str(), nullptr, nullptr);
    for (const fs::path& p : what.items) {
        ComPtr<IShellItem> item;
        HRESULT hr = ItemOf(p, item);
        if (FAILED(hr)) return hr;
        switch (what.kind) {
            case FileOpKind::Copy: hr = op->CopyItem(item.Get(), into.Get(), nullptr, nullptr); break;
            case FileOpKind::Move: hr = op->MoveItem(item.Get(), into.Get(), nullptr, nullptr); break;
            case FileOpKind::Rename: hr = op->RenameItem(item.Get(), what.name.c_str(), nullptr); break;
            default: hr = op->DeleteItem(item.Get(), nullptr); break;
        }
        if (FAILED(hr)) return hr;
    }
    return S_OK;
}

DWORD FlagsOf(const FileOp& op, bool quiet) {
    DWORD flags = FOFX_SHOWELEVATIONPROMPT | FOF_NOCONFIRMMKDIR;
    if (op.kind == FileOpKind::Delete) flags |= FOF_NOCONFIRMATION;
    else flags |= FOFX_ADDUNDORECORD | FOF_ALLOWUNDO;
    if (op.kind == FileOpKind::Recycle) flags |= FOFX_RECYCLEONDELETE | FOF_WANTNUKEWARNING;   // asks before it deletes what does not fit into the Recycle Bin
    // a copy next to the original gets a name of its own ("x - Copy")
    if (op.kind == FileOpKind::Copy && std::all_of(op.items.begin(), op.items.end(), [&](const fs::path& p) { return SamePath(p.parent_path(), op.into); }))
        flags |= FOF_RENAMEONCOLLISION;
    if (quiet) flags = (flags & ~static_cast<DWORD>(FOFX_SHOWELEVATIONPROMPT | FOF_WANTNUKEWARNING)) | FOF_NO_UI;
    return flags;
}

}  // namespace

FileOpResult RunFileOp(HWND owner, const FileOp& what, bool quiet) {
    FileOpResult res;
    if (what.items.empty() && what.kind != FileOpKind::NewFolder) return res;
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    HRESULT ran = S_OK;
    {
        auto sink = Microsoft::WRL::Make<Sink>();
        sink->into = what.kind == FileOpKind::Rename ? what.items.front().parent_path() : what.into;
        ComPtr<IFileOperation> op;
        res.error = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&op));
        if (SUCCEEDED(res.error)) res.error = op->SetOperationFlags(FlagsOf(what, quiet));
        if (SUCCEEDED(res.error) && owner) op->SetOwnerWindow(owner);
        if (SUCCEEDED(res.error)) res.error = Queue(op.Get(), what);   // one item that is gone: nothing is done at all
        if (SUCCEEDED(res.error)) {
            DWORD cookie = 0;
            const bool listening = SUCCEEDED(op->Advise(sink.Get(), &cookie));
            ran = op->PerformOperations();
            BOOL aborted = FALSE;
            op->GetAnyOperationsAborted(&aborted);
            res.cancelled = aborted != FALSE;
            if (listening) op->Unadvise(cookie);
            res.created = std::move(sink->created);
        }
    }
    if (SUCCEEDED(init)) CoUninitialize();
    if (SUCCEEDED(res.error)) {
        if (what.kind == FileOpKind::Copy || what.kind == FileOpKind::NewFolder || what.kind == FileOpKind::Rename) res.done = res.created.size();
        else res.done = static_cast<size_t>(std::count_if(what.items.begin(), what.items.end(), [](const fs::path& p) { return !Exists(p); }));
    }
    diag::Info(L"file operation {}: {} item(s), {} done, start 0x{:08X}, result 0x{:08X}, cancelled {}", static_cast<int>(what.kind), what.items.size(), res.done,
               static_cast<unsigned>(res.error), static_cast<unsigned>(ran), res.cancelled);
    return res;
}

std::vector<fs::path> ItemsToTransfer(const std::vector<fs::path>& items, const fs::path& into, bool move) {
    std::vector<fs::path> out;
    for (const fs::path& p : items) {
        if (IsSameOrBelow(into, p)) return {};
        if (!move || !SamePath(p.parent_path(), into)) out.push_back(p);
    }
    return out;
}

}  // namespace lycan
