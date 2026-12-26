#include "pch.h"
// The main window: changing the files of a folder that is browsed (DESIGN.md "本機瀏覽", step 2): delete, rename, new folder, the
// clipboard, and drag and drop. Everything that changes a file goes through lycan::RunFileOp, which lets Windows do it.
#include "MainWindowShared.h"

#include <shlobj_core.h>

#include "lycan/fileops.h"
#include "lycan/localfolder.h"
#include "lycan/repack.h"

namespace winrt::LycanZip::implementation
{
    using Windows::ApplicationModel::DataTransfer::DataPackageOperation;
    using Windows::ApplicationModel::DataTransfer::DragDrop::DragDropModifiers;

    static uint32_t FolderNodeId(TreeViewNode const& tn) { return tn.Content().as<LycanZip::EntryRow>().NodeId(); }

    static std::wstring NameOf(fs::path const& p) { return p.has_filename() ? p.filename().wstring() : p.wstring(); }

    static std::wstring SystemErrorText(HRESULT hr)
    {
        return std::wstring{hresult_error(hr).message()};
    }

    // `path` after the folder `from` has become `to`
    static fs::path Rebased(fs::path const& path, fs::path const& from, fs::path const& to)
    {
        const std::wstring rest = path.wstring().substr(from.wstring().size());
        return fs::path(to.wstring() + rest);
    }

    // ---------------------------------------------------------------- Running an operation

    // On a thread of its own: a big copy must not freeze the window. Windows shows its progress window (with Cancel) and its questions.
    void MainWindow::StartFileOp(lycan::FileOp op, std::function<void()> after)
    {
        ++fileOps_;
        std::thread([weak = get_weak(), dq = dispatcher_, hwnd = Hwnd(), op = std::move(op), after = std::move(after)] {
            lycan::FileOpResult res;
            try { res = lycan::RunFileOp(hwnd, op, _wgetenv(L"LYCAN_NO_DIALOGS") != nullptr); }
            catch (...) { res.error = E_FAIL; }
            dq.TryEnqueue([weak, op, res, after] {
                if (after) after();
                if (auto s = weak.get()) s->FinishFileOp(op, res);
            });
        }).detach();
    }

    void MainWindow::FinishFileOp(lycan::FileOp const& op, lycan::FileOpResult const& res)
    {
        --fileOps_;
        if (closing_) return;
        if (FAILED(res.error)) ShowMessage(lycan::Tr(L"main.file_operation_failed"), hstring{SystemErrorText(res.error)});

        // a folder got another name or place: what points into it follows
        bool followed = false;
        if ((op.kind == lycan::FileOpKind::Rename || op.kind == lycan::FileOpKind::Move) && op.items.size() == 1 && res.created.size() == 1)
        {
            const auto follow = [&](fs::path& p) { if (lycan::IsSameOrBelow(p, op.items[0])) p = Rebased(p, op.items[0], res.created[0]); };
            for (auto& p : browseHistory_) follow(p);
            if (folder_)
                if (fs::path shown = folder_->Folder(); lycan::IsSameOrBelow(shown, op.items[0]))
                {
                    follow(shown);
                    followed = true;
                    BrowseAsync(shown, {}, BrowseKind::Refresh);
                }
        }
        if (!folder_) return;

        std::vector<fs::path> dirs;
        if (!op.into.empty()) dirs.push_back(op.into);
        for (auto const& p : op.items)
            if (std::find(dirs.begin(), dirs.end(), p.parent_path()) == dirs.end()) dirs.push_back(p.parent_path());
        RelistTreeAsync(std::move(dirs));

        // what is new gets selected, when it is in the folder that is shown
        selectAfter_.clear();
        for (auto const& p : res.created)
            if (lycan::FolderAbove(p) == folder_->Folder()) selectAfter_.insert(p.filename().wstring());
        if (!followed) RefreshFolder();
    }

    // ---------------------------------------------------------------- Delete, rename, new folder

    fire_and_forget MainWindow::DeleteFilesAsync(std::vector<fs::path> paths, bool permanent)
    {
        auto strong = get_strong();
        if (paths.empty() || dialogOpen_) co_return;
        const bool noBin = !std::all_of(paths.begin(), paths.end(), [](fs::path const& p) { return CanRecycle(p); });
        if (permanent || noBin)
        {   // cannot be undone: always a question. (Into the Recycle Bin there is none, as in Explorer.)
            auto dlg = MakeDialog(lycan::Tr(L"main.delete_permanently_title"), L"\uE74D");
            StackPanel sp;
            sp.Spacing(10);
            sp.MaxWidth(440);
            const auto line = [&](std::wstring const& text, double opacity) {
                TextBlock t;
                t.Text(hstring{text});
                t.TextWrapping(TextWrapping::Wrap);
                t.Opacity(opacity);
                sp.Children().Append(t);
            };
            line(paths.size() == 1 ? lycan::Tf(L"main.delete_permanently_one", NameOf(paths[0])) : lycan::Tf(L"main.delete_permanently_many", paths.size()), 1);
            if (noBin && !permanent) line(std::wstring{lycan::Tr(L"main.drive_has_no_recycle_bin")}, 0.8);
            dlg.Content(sp);
            dlg.PrimaryButtonText(lycan::Tr(L"main.delete_permanently"));
            dlg.CloseButtonText(lycan::Tr(L"main.cancel"));
            dlg.DefaultButton(ContentDialogButton::Close);
            if (co_await ShowDialogAsync(dlg) != ContentDialogResult::Primary) co_return;
        }
        StartFileOp({permanent || noBin ? lycan::FileOpKind::Delete : lycan::FileOpKind::Recycle, std::move(paths), {}, {}});
    }

    fire_and_forget MainWindow::RenameFileAsync(fs::path path)
    {
        auto strong = get_strong();
        if (dialogOpen_) co_return;
        const std::wstring old = path.filename().wstring();
        std::error_code ec;
        const size_t stem = fs::is_directory(path, ec) ? old.size() : path.stem().wstring().size();   // the part before the extension is selected, as in Explorer
        const std::wstring name{co_await AskEntryNameAsync(lycan::Tr(L"main.rename"), hstring{old}, static_cast<int32_t>(stem))};
        if (name.empty() || name == old) co_return;
        const bool onlyCase = CompareStringOrdinal(name.c_str(), -1, old.c_str(), -1, TRUE) == CSTR_EQUAL;
        if (!onlyCase && fs::exists(fs::symlink_status(path.parent_path() / name, ec)))
        {
            ShowMessage(lycan::Tr(L"main.name_already_exists"), hstring{lycan::Tf(L"main.there_already_item_called_here", name)});
            co_return;
        }
        StartFileOp({lycan::FileOpKind::Rename, {path}, {}, name});
    }

    fire_and_forget MainWindow::NewLocalFolderAsync(fs::path into)
    {
        auto strong = get_strong();
        if (dialogOpen_) co_return;
        const std::wstring proposal = UniquePath(into / std::wstring{lycan::Tr(L"main.new_folder_name")}).filename().wstring();
        const std::wstring name{co_await AskEntryNameAsync(lycan::Tr(L"main.new_folder_name"), hstring{proposal}, static_cast<int32_t>(proposal.size()))};
        if (name.empty()) co_return;
        std::error_code ec;
        if (fs::exists(fs::symlink_status(into / name, ec)))
        {
            ShowMessage(lycan::Tr(L"main.name_already_exists"), hstring{lycan::Tf(L"main.there_already_item_called_here", name)});
            co_return;
        }
        StartFileOp({lycan::FileOpKind::NewFolder, {}, into, name});
    }

    // ---------------------------------------------------------------- The clipboard, shared with Explorer

    static UINT DropEffectFormat()
    {
        static const UINT f = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
        return f;
    }

    // Plain clipboard data and no OLE object: it stays there after this program has ended
    void MainWindow::PutFilesOnClipboard(std::vector<fs::path> const& paths, bool cut)
    {
        if (paths.empty()) return;
        std::wstring names;
        for (auto const& p : paths) names += p.wstring() + L'\0';
        names += L'\0';
        HGLOBAL files = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPFILES) + names.size() * sizeof(wchar_t));
        HGLOBAL effect = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
        if (files && effect && OpenClipboard(Hwnd()))
        {
            auto* d = static_cast<DROPFILES*>(GlobalLock(files));
            d->pFiles = sizeof(DROPFILES);
            d->fWide = TRUE;
            memcpy(d + 1, names.data(), names.size() * sizeof(wchar_t));
            GlobalUnlock(files);
            *static_cast<DWORD*>(GlobalLock(effect)) = cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY | DROPEFFECT_LINK;
            GlobalUnlock(effect);
            EmptyClipboard();
            if (SetClipboardData(CF_HDROP, files)) files = nullptr;   // (the clipboard owns it now)
            if (SetClipboardData(DropEffectFormat(), effect)) effect = nullptr;
            CloseClipboard();
        }
        if (files) GlobalFree(files);
        if (effect) GlobalFree(effect);
    }

    bool MainWindow::ClipboardIsCut()
    {
        bool cut = false;
        if (!OpenClipboard(Hwnd())) return false;
        if (HANDLE h = GetClipboardData(DropEffectFormat()))
            if (auto const* e = static_cast<DWORD const*>(GlobalLock(h)))
            {
                cut = (*e & DROPEFFECT_MOVE) && !(*e & DROPEFFECT_COPY);
                GlobalUnlock(h);
            }
        CloseClipboard();
        return cut;
    }

    void MainWindow::PasteIntoFolder(std::vector<fs::path> const& paths, fs::path const& into)
    {
        const bool cut = ClipboardIsCut();
        auto items = lycan::ItemsToTransfer(paths, into, cut);
        if (items.empty()) return;
        StartFileOp({cut ? lycan::FileOpKind::Move : lycan::FileOpKind::Copy, std::move(items), into, {}}, cut ? std::function<void()>([seq = GetClipboardSequenceNumber(), hwnd = Hwnd()] {
            // files that were cut can be pasted once
            if (GetClipboardSequenceNumber() == seq && OpenClipboard(hwnd)) { EmptyClipboard(); CloseClipboard(); }
        }) : nullptr);
    }

    // ---------------------------------------------------------------- Menus

    // canChange: not for a drive or one of the places at the top of the tree; keys: the shortcuts belong to the list, not to the tree
    void MainWindow::AddFileOpMenuItems(MenuFlyout const& fly, std::vector<fs::path> const& paths, bool canChange, fs::path const& pasteInto, bool keys)
    {
        auto add = [&](hstring const& text, std::function<void()> fn, hstring const& accel, const wchar_t* glyph, IconTone tone = IconTone::None) {
            MenuFlyoutItem item;
            item.Text(text);
            if (keys && !accel.empty()) item.KeyboardAcceleratorTextOverride(accel);
            item.Icon(MenuIcon(glyph, tone, RootGrid().ActualTheme() != ElementTheme::Light));
            item.Click([fn = std::move(fn)](auto&&, auto&&) { fn(); });
            fly.Items().Append(item);
        };
        if (canChange) add(lycan::Tr(L"main.cut"), [this, paths] { PutFilesOnClipboard(paths, true); }, L"Ctrl+X", L"\uE8C6");
        add(lycan::Tr(L"main.copy"), [this, paths] { PutFilesOnClipboard(paths, false); }, L"Ctrl+C", L"\uE8C8");
        if (!pasteInto.empty() && ClipboardHasFiles()) add(lycan::Tr(L"main.paste"), [this, pasteInto] { PasteFilesAsync(pasteInto.wstring(), true); }, {}, L"\uE77F");
        if (!canChange) return;
        if (paths.size() == 1) add(lycan::Tr(L"main.rename"), [this, p = paths[0]] { RenameFileAsync(p); }, L"F2", L"\uE8AC");
        add(lycan::Tr(L"main.delete"), [this, paths] { DeleteFilesAsync(paths, GetKeyState(VK_SHIFT) < 0); }, L"Delete", L"\uE74D", IconTone::Danger);
    }

    // Right click on a folder of the tree on the left or of the path bar
    void MainWindow::AddFolderPathMenuItems(MenuFlyout const& fly, fs::path const& dir, bool canChange)
    {
        auto add = [&](hstring const& text, std::function<void()> fn, const wchar_t* glyph) {
            MenuFlyoutItem item;
            item.Text(text);
            item.Icon(MenuIcon(glyph));
            item.Click([fn = std::move(fn)](auto&&, auto&&) { fn(); });
            fly.Items().Append(item);
        };
        add(lycan::Tr(L"main.open_folder"), [this, dir] { BrowseAsync(dir, {}, BrowseKind::Go); }, L"\uE838");
        add(lycan::Tr(L"main.new_folder"), [this, dir] { NewLocalFolderAsync(dir); }, L"\uE8F4");
        fly.Items().Append(MenuFlyoutSeparator{});
        AddFileOpMenuItems(fly, {dir}, canChange, dir, false);
        fly.Items().Append(MenuFlyoutSeparator{});
        add(lycan::Tr(L"main.copy_path"), [dir] { CopyText(dir.wstring()); }, L"\uE8C8");
        add(lycan::Tr(L"main.show_explorer"), [dir] {
            if (PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(dir.c_str()))
            {
                SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
                ILFree(pidl);
            }
        }, L"\uE8DA");
        add(lycan::Tr(L"main.properties"), [this, dir] { SHObjectProperties(Hwnd(), SHOP_FILEPATH, dir.c_str(), nullptr); }, L"\uE946");
    }

    // ---------------------------------------------------------------- Dragging

    // Files of the folder are dragged as they are, with the data object of the shell. The target does the whole move itself: this side
    // never deletes anything, whatever effect comes back.
    void MainWindow::DragFiles(std::vector<fs::path> paths)
    {
        if (paths.empty() || !dragPaths_.empty()) return;
        ActiveList().ReleasePointerCaptures();
        dragPaths_ = std::move(paths);
        FolderTree().IsHitTestVisible(false);   // some rows of a TreeView keep the drag events for themselves: the pane behind it gets them, DropPlaceAt finds the row
        lycan_app::RunFileDrag(Hwnd(), dragPaths_);
        FolderTree().IsHitTestVisible(true);
        dragPaths_.clear();
        RefreshFolder();
    }

    // The row of the tree under the pointer, by its place (hit testing leaves out rows during a drag)
    static TreeViewItem RowAt(DependencyObject const& root, DragEventArgs const& e)
    {
        using Microsoft::UI::Xaml::Media::VisualTreeHelper;
        for (int32_t i = 0, n = VisualTreeHelper::GetChildrenCount(root); i < n; ++i)
        {
            const auto child = VisualTreeHelper::GetChild(root, i);
            if (const auto item = child.try_as<TreeViewItem>())
            {
                const auto p = e.GetPosition(item);
                if (p.X >= 0 && p.Y >= 0 && p.X < item.ActualWidth() && p.Y < item.ActualHeight()) return item;
            }
            else if (const auto found = RowAt(child, e)) return found;
        }
        return nullptr;
    }

    // Where something that is dropped now would go; nothing: not over the list or the tree of a folder
    std::optional<MainWindow::DropPlace> MainWindow::DropPlaceAt(DragEventArgs const& e)
    {
        if (!folder_ || !tree_ || view_ != View::Archive || compact_ || dialogOpen_) return std::nullopt;
        const auto over = [&](FrameworkElement const& el) {
            if (el.Visibility() != Visibility::Visible || el.ActualWidth() <= 0) return false;
            const auto p = e.GetPosition(el);
            return p.X >= 0 && p.Y >= 0 && p.X < el.ActualWidth() && p.Y < el.ActualHeight();
        };
        using Microsoft::UI::Xaml::Media::VisualTreeHelper;
        if (const FrameworkElement list = ActiveList(); over(list))
        {
            DropPlace place{folder_->Folder(), false};
            for (auto const& hit : VisualTreeHelper::FindElementsInHostCoordinates(e.GetPosition(nullptr), list))
                if (auto row = RowFromSource(hit))
                {
                    if (row.NodeId() >= tree_->NodeCount()) break;
                    auto const& n = tree_->Node(row.NodeId());
                    const fs::path p = folder_->PathOf(n.entryIndex);
                    if (n.isDir) place.path = p;
                    else if (IsArchivePath(p)) place = {p, true};
                    break;
                }
            return place;
        }
        if (TreePane().Visibility() == Visibility::Visible && over(FolderTree()))
        {
            if (const auto item = RowAt(FolderTree(), e))
                if (auto tn = FolderTree().NodeFromContainer(item)) return DropPlace{folderPaths_.at(FolderNodeId(tn)), false};
            return DropPlace{};   // beside the folders: nowhere
        }
        return std::nullopt;
    }

    // The rules of Explorer: Shift moves, Ctrl copies, otherwise a move on the same drive and a copy to another one
    static bool DropMoves(DragDropModifiers keys, DataPackageOperation allowed, std::vector<fs::path> const& paths, fs::path const& into)
    {
        if ((allowed & DataPackageOperation::Move) != DataPackageOperation::Move) return false;   // (files another program has unpacked for this drop)
        const auto held = [&](DragDropModifiers k) { return (static_cast<uint32_t>(keys) & static_cast<uint32_t>(k)) != 0; };
        if (held(DragDropModifiers::Control)) return false;
        if (held(DragDropModifiers::Shift)) return true;
        const std::wstring to = into.root_name().wstring();
        return !paths.empty() && CompareStringOrdinal(paths[0].root_name().c_str(), -1, to.c_str(), -1, TRUE) == CSTR_EQUAL;
    }

    static fire_and_forget ReadDroppedPaths(Windows::ApplicationModel::DataTransfer::DataPackageView view, std::function<void(std::vector<fs::path>)> done)
    {
        std::vector<fs::path> paths;
        try
        {
            for (auto const& it : co_await view.GetStorageItemsAsync())
                if (!it.Path().empty()) paths.emplace_back(std::wstring(it.Path()));
        }
        catch (...) {}
        done(std::move(paths));
    }

    // True when the drag is over a folder: the caption says what would happen
    bool MainWindow::FolderDragOver(DragEventArgs const& e)
    {
        const auto place = DropPlaceAt(e);
        if (!place)
        {
            if (dragPaths_.empty()) return false;
            e.AcceptedOperation(DataPackageOperation::None);   // our own files over the rest of the window
            return true;
        }
        if (dragPaths_.empty() && !dragAsked_)
        {   // from another program: whether it is the same drive is known once the names are here
            dragAsked_ = true;
            FolderTree().IsHitTestVisible(false);   // (see DragFiles)
            ReadDroppedPaths(e.DataView(), [weak = get_weak()](std::vector<fs::path> paths) { if (auto s = weak.get()) if (s->dragAsked_) s->foreignPaths_ = std::move(paths); });
        }
        auto const& paths = dragPaths_.empty() ? foreignPaths_ : dragPaths_;
        const bool move = !place->archive && DropMoves(e.Modifiers(), e.AllowedOperations(), paths, place->path);
        const bool ok = !place->path.empty() && (e.AllowedOperations() & DataPackageOperation::Copy) == DataPackageOperation::Copy &&
                        (paths.empty() || (place->archive ? std::find(paths.begin(), paths.end(), place->path) == paths.end() : !lycan::ItemsToTransfer(paths, place->path, move).empty()));
        // Never "Move": a program that is told so may delete the originals itself, while they are still being moved here. The caption says it.
        e.AcceptedOperation(ok ? DataPackageOperation::Copy : DataPackageOperation::None);
        if (ok && !paths.empty())
        {
            e.DragUIOverride().Caption(hstring{lycan::Tf(place->archive ? L"main.drop_add_to" : move ? L"main.drop_move_to" : L"main.drop_copy_to", NameOf(place->path))});
            e.DragUIOverride().IsGlyphVisible(false);
        }
        return true;
    }

    bool MainWindow::FolderDrop(DragEventArgs const& e)
    {
        const auto place = DropPlaceAt(e);
        const bool own = !dragPaths_.empty();
        ForgetDrag();
        if (!place) return own;
        e.AcceptedOperation(DataPackageOperation::Copy);   // (see FolderDragOver)
        lycan::diag::Info(L"drop on {}: own {}, keys {}, allowed {}", lycan::diag::Name(place->path), own, static_cast<uint32_t>(e.Modifiers()), static_cast<uint32_t>(e.AllowedOperations()));
        if (place->path.empty()) return true;
        auto run = [weak = get_weak(), place = *place, keys = e.Modifiers(), allowed = e.AllowedOperations()](std::vector<fs::path> paths, DragOperationDeferral hold) {
            auto s = weak.get();
            const auto end = [hold] { if (hold) hold.Complete(); };
            if (!s || paths.empty()) { end(); return; }
            if (place.archive)
            {
                end();
                if (std::find(paths.begin(), paths.end(), place.path) == paths.end()) s->AddToArchiveFileAsync(place.path, std::move(paths));
                return;
            }
            const bool move = DropMoves(keys, allowed, paths, place.path);
            auto items = lycan::ItemsToTransfer(paths, place.path, move);
            if (items.empty()) { end(); return; }
            std::error_code ec;
            // what another program has unpacked into the temporary folder may be deleted as soon as the drop ends
            const bool wait = lycan::IsSameOrBelow(items[0], fs::temp_directory_path(ec));
            if (!wait) end();
            s->PlaySfx(L"drop");
            s->StartFileOp({move ? lycan::FileOpKind::Move : lycan::FileOpKind::Copy, std::move(items), place.path, {}}, wait ? std::function<void()>(end) : nullptr);
        };
        if (own) run(dragPaths_, nullptr);
        else ReadDroppedPaths(e.DataView(), [run, hold = e.GetDeferral()](std::vector<fs::path> paths) { run(std::move(paths), hold); });
        return true;
    }

    void MainWindow::ForgetDrag()
    {
        dragAsked_ = false;
        foreignPaths_.clear();
        if (dragPaths_.empty()) FolderTree().IsHitTestVisible(true);
    }

    // ---------------------------------------------------------------- Dropped on an archive in the list: added to it, the originals stay

    fire_and_forget MainWindow::AddToArchiveFileAsync(fs::path archive, std::vector<fs::path> paths)
    {
        auto strong = get_strong();
        lycan::OpenOptions oo;
        oo.tempDir = lycan_app::ScratchOverride();
        std::wstring format, error;
        bool canModify = false, ask = false;
        int clashes = 0;
        SetBusy(true);
        co_await resume_background();
        try
        {
            auto src = lycan::ArchiveSource::Open(archive, oo);
            format = src->FormatName();
            canModify = src->Caps().canModify;
            lycan::ArchiveType type;
            // a password, or names that would be written again: the view of the archive has the questions for that
            ask = src->Caps().encrypted || (src->NameEncoding().applicable && lycan::WritableTypeOf(*src, type) && type == lycan::ArchiveType::Tar);
            const lycan::ArchiveTree tree(src->Entries());
            for (auto const& p : paths) if (tree.Find(NameOf(p)) != lycan::kNoNode) ++clashes;
        }
        catch (lycan::Error const& e) { error = e.message().Text(); }
        catch (std::exception const& e) { error = FromUtf8(e.what()); }
        const DWORD attr = GetFileAttributesW(archive.c_str());
        co_await resume_ui{dispatcher_};
        SetBusy(false);
        if (closing_) co_return;
        if (!error.empty()) { ShowMessage(lycan::Tr(L"main.archive_could_not_be_changed"), hstring{error}); co_return; }
        if (!canModify)
        {
            ShowMessage(lycan::Tr(L"main.archive_cannot_be_changed_directly"), hstring{lycan::Tf(L"main.cannot_be_changed_place_only_zip", format)});
            co_return;
        }
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_READONLY)) { ShowMessage(lycan::Tr(L"main.archive_read_only"), lycan::Tr(L"main.file_set_read_only_cannot_be")); co_return; }
        if (ask) { ShowMessage(lycan::Tr(L"main.archive_could_not_be_changed"), hstring{lycan::Tf(L"main.open_archive_to_add", NameOf(archive))}); co_return; }
        lycan::UpdateMode mode = lycan::UpdateMode::AddReplace;
        if (clashes)
        {
            const int32_t chosen = co_await ChooseAddModeAsync(clashes);
            if (chosen < 0) co_return;
            mode = static_cast<lycan::UpdateMode>(chosen);
        }
        lycan::UpdateOptions uo;
        uo.mode = mode;
        uo.compress.tempDir = lycan_app::ScratchOverride();
        uo.compress.skipThumbsDb = settings_.skipThumbsDb;
        uo.keepBackup = settings_.keepBackupOnModify;
        TaskMeta meta;
        meta.archive = archive;
        meta.isUpdate = true;
        PlaySfx(L"drop");
        std::lock_guard lk(metaM_);
        taskMeta_[queue_.EnqueueUpdate(archive, {lycan::UpdateOp::Add(L"", std::move(paths))}, uo)] = std::move(meta);
    }
}
