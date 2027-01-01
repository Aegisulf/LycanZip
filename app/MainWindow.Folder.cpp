#include "pch.h"
// The main window: browsing the folders of this PC (DESIGN.md "本機瀏覽"). The archive view shows a folder instead of an archive:
// folder_ is set and current_ is empty, so everything that needs an archive stays out of the way by itself.
#include "MainWindowShared.h"

#include <shlwapi.h>

#include "lycan/localfolder.h"

namespace winrt::LycanZip::implementation
{
    static uint32_t FolderNodeId(TreeViewNode const& tn) { return tn.Content().as<LycanZip::EntryRow>().NodeId(); }

    // Hidden and system items are listed when Explorer lists them
    static lycan::LocalFolderSource::Options ListOptions()
    {
        SHELLSTATEW st{};
        SHGetSetSettings(&st, SSF_SHOWALLOBJECTS | SSF_SHOWSUPERHIDDEN, FALSE);
        lycan::LocalFolderSource::Options o;
        o.hidden = st.fShowAllObjects != 0;
        o.system = o.hidden && st.fShowSuperHidden != 0;
        return o;
    }

    static fs::path KnownFolder(KNOWNFOLDERID const& id)
    {
        PWSTR p = nullptr;
        fs::path out;
        if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) out = p;
        CoTaskMemFree(p);
        return out;
    }

    // Only a folder marked read-only or system can have a desktop.ini with an icon (the rule of Explorer), so no other folder is asked.
    // Not on a network drive (it may not answer), and not a folder that is only online (reading its desktop.ini would download it).
    std::wstring MainWindow::OwnIconKey(fs::path const& folder, uint32_t attributes)
    {
        if (!(attributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_SYSTEM)) || lycan::LocalFolderSource::OnlineOnly(attributes)) return {};
        const std::wstring root = folder.root_path().wstring();
        if (root.size() != 3 || GetDriveTypeW(root.c_str()) == DRIVE_REMOTE) return {};
        return lycan_app::kIconOfPath + folder.wstring();
    }

    std::vector<MainWindow::FolderItem> MainWindow::FolderItems(lycan::LocalFolderSource const& src)
    {
        std::vector<FolderItem> items;
        for (auto const& e : src.Entries()) if (e.isDir) items.push_back({e.path, OwnIconKey(src.Folder() / e.path, e.attributes)});
        std::sort(items.begin(), items.end(), [](auto const& a, auto const& b) { return StrCmpLogicalW(a.name.c_str(), b.name.c_str()) < 0; });
        return items;
    }

    // The list that a TreeView is made of (the tree itself cannot scroll to a node)
    static ListViewBase ListInside(DependencyObject const& root)
    {
        using Microsoft::UI::Xaml::Media::VisualTreeHelper;
        for (int i = 0, n = VisualTreeHelper::GetChildrenCount(root); i < n; ++i)
        {
            auto c = VisualTreeHelper::GetChild(root, i);
            if (auto list = c.try_as<ListViewBase>()) return list;
            if (auto list = ListInside(c)) return list;
        }
        return nullptr;
    }

    // What the view shows: the archive or the folder (null on the home page)
    lycan::IFileSource* MainWindow::Source() const
    {
        return current_ ? static_cast<lycan::IFileSource*>(current_.get()) : folder_.get();
    }

    // ---------------------------------------------------------------- Going to a folder

    void MainWindow::OnBrowseFoldersClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&)
    {
        const fs::path last = settings_.browseFolder;
        BrowseAsync(last.empty() ? KnownFolder(FOLDERID_Downloads) : last, {}, BrowseKind::Start);
    }

    void MainWindow::OnNavBackClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&)
    {
        if (current_)
        {
            if (!returnFolder_.empty()) BrowseAsync(returnFolder_, returnSelect_, BrowseKind::Back);
            return;
        }
        if (!folder_ || browseHistory_.empty()) return;
        const fs::path to = browseHistory_.back();
        browseHistory_.pop_back();
        const fs::path from = folder_->Folder();
        BrowseAsync(to, lycan::FolderAbove(from) == to ? from.filename().wstring() : std::wstring(), BrowseKind::Back);
    }

    // Where "up" leads from the folder that is shown, or from the top of the archive (empty: nowhere). An archive that was opened from
    // inside another one is a copy in our temporary folder, which is no place to browse.
    fs::path MainWindow::FolderAboveView() const
    {
        if (folder_) return lycan::FolderAbove(folder_->Folder());
        return current_ && lycan_app::OpenTempOwnerDir(currentPath_).empty() ? lycan::FolderAbove(currentPath_) : fs::path();
    }

    void MainWindow::BrowseUp()
    {
        const fs::path up = FolderAboveView();
        if (up.empty()) return;
        if (!folder_ && up == returnFolder_) OnNavBackClick(nullptr, nullptr);   // it was opened from there: no new step in the history
        else BrowseAsync(up, (folder_ ? folder_->Folder() : currentPath_).filename().wstring(), BrowseKind::Go);
    }

    // ---------------------------------------------------------------- The path bar as text

    // The part of the path bar that an event came from (null: the empty space, or the "..." of a long path)
    static BreadcrumbBarItem CrumbUnder(Windows::Foundation::IInspectable const& source)
    {
        for (auto d = source.try_as<DependencyObject>(); d; d = Media::VisualTreeHelper::GetParent(d))
            if (auto item = d.try_as<BreadcrumbBarItem>()) return item;
        return nullptr;
    }

    void MainWindow::OnPathBoxTapped(Windows::Foundation::IInspectable const&, Input::TappedRoutedEventArgs const& args)
    {
        if (!folder_ || PathEdit().Visibility() == Visibility::Visible) return;
        if (auto item = CrumbUnder(args.OriginalSource()))
        {   // the folders above are links; the last part is the folder that is shown
            auto crumb = item.Content().try_as<LycanZip::CrumbItem>();
            if (!crumb || crumb.LastVisibility() != Visibility::Visible) return;
        }
        args.Handled(true);
        BeginPathEdit();
    }

    void MainWindow::BeginPathEdit()
    {
        if (!folder_) return;
        PathEdit().Text(hstring{folder_->Folder().wstring()});
        Crumbs().Visibility(Visibility::Collapsed);
        PathEdit().Visibility(Visibility::Visible);
        PathEdit().UpdateLayout();
        PathEdit().Focus(FocusState::Programmatic);
        PathEdit().SelectAll();
    }

    void MainWindow::EndPathEdit()
    {
        if (PathEdit().Visibility() != Visibility::Visible) return;
        PathEdit().Visibility(Visibility::Collapsed);
        Crumbs().Visibility(Visibility::Visible);
    }

    void MainWindow::OnPathEditLostFocus(Windows::Foundation::IInspectable const&, RoutedEventArgs const&)
    {
        if (auto menu = PathEdit().ContextFlyout(); menu && menu.IsOpen()) return;   // its own menu (paste)
        EndPathEdit();
    }

    void MainWindow::OnPathEditKeyDown(Windows::Foundation::IInspectable const&, Input::KeyRoutedEventArgs const& args)
    {
        const bool enter = args.Key() == Windows::System::VirtualKey::Enter;
        if (!enter && args.Key() != Windows::System::VirtualKey::Escape) return;
        args.Handled(true);
        const std::wstring text{PathEdit().Text()};
        ActiveList().Focus(FocusState::Programmatic);
        EndPathEdit();
        if (enter) GoToTypedPathAsync(text);
    }

    // A folder is shown, an archive is opened, and any other file is selected in its folder
    fire_and_forget MainWindow::GoToTypedPathAsync(std::wstring text)
    {
        auto strong = get_strong();
        if (!folder_) co_return;
        const fs::path to = lycan::PathFromInput(std::move(text), folder_->Folder());
        if (to.empty() || to == folder_->Folder()) co_return;
        const uint64_t seq = browseSeq_;
        co_await resume_background();   // (a network path can take a while to answer)
        const DWORD attributes = GetFileAttributesW(lycan::ToLongPath(to).c_str());
        co_await resume_ui{dispatcher_};
        if (closing_ || !folder_ || seq != browseSeq_) co_return;   // the user went somewhere else meanwhile
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY)) BrowseAsync(to, {}, BrowseKind::Go);   // (it says so when there is no such folder)
        else if (IsArchivePath(to)) OpenArchiveChecked(to);
        else BrowseAsync(to.parent_path(), to.filename().wstring(), BrowseKind::Go);
    }

    // Right click on the path bar: the folder under the pointer, otherwise the one that is shown
    void MainWindow::OnPathContextRequested(UIElement const& sender, Input::ContextRequestedEventArgs const& args)
    {
        if (!Source() || !tree_ || PathEdit().Visibility() == Visibility::Visible) return;   // (the text box has its own menu)
        const size_t count = folder_ ? crumbPaths_.size() : crumbNodes_.size();
        size_t at = count - 1;
        if (auto item = CrumbUnder(args.OriginalSource()))
        {
            uint32_t i = 0;
            if (!item.Content().try_as<LycanZip::CrumbItem>()) return;   // the "..." of a long path
            if (Crumbs().ItemsSource().as<Windows::Foundation::Collections::IVector<Windows::Foundation::IInspectable>>().IndexOf(item.Content(), i) && i < count) at = i;
        }
        args.Handled(true);
        MenuFlyout fly;
        if (folder_)
        {
            AddFolderPathMenuItems(fly, crumbPaths_[at], false);
            MenuFlyoutItem edit;
            edit.Text(lycan::Tr(L"main.edit_path"));
            edit.KeyboardAcceleratorTextOverride(L"Alt+D");
            edit.Icon(MenuIcon(L"\uE70F"));
            // after the menu has closed: it gives the focus back to where it was
            edit.Click([weak = get_weak()](auto&&, auto&&) {
                if (auto s = weak.get()) s->dispatcher_.TryEnqueue(Microsoft::UI::Dispatching::DispatcherQueuePriority::Low, [weak] { if (auto m = weak.get()) m->BeginPathEdit(); });
            });
            fly.Items().InsertAt(1, edit);
        }
        else AddArchiveNodeMenuItems(fly, crumbNodes_[at]);
        lycan_app::RefreshCursorWhenOpened(fly);
        Windows::Foundation::Point pt{};
        if (args.TryGetPosition(sender, pt))
        {
            Primitives::FlyoutShowOptions opt;
            opt.Position(pt);
            fly.ShowAt(sender, opt);
        }
        else fly.ShowAt(sender.as<FrameworkElement>());
    }

    // The ring over the content only when the list takes a moment (a network folder): a quick one must not flash it
    fire_and_forget MainWindow::ShowBrowseBusyAsync(uint64_t seq)
    {
        auto strong = get_strong();
        co_await winrt::resume_after(300ms);
        co_await resume_ui{dispatcher_};
        if (closing_ || seq != browseSeq_ || !browsePending_) co_return;
        browseBusy_ = true;
        SetBusy(true);
    }

    // Drops a list that is still on its way
    void MainWindow::EndBrowse()
    {
        ++browseSeq_;
        browsePending_ = false;
        if (browseBusy_) { browseBusy_ = false; SetBusy(false); }
    }

    fire_and_forget MainWindow::BrowseAsync(fs::path dir, std::wstring select, BrowseKind kind)
    {
        auto strong = get_strong();
        const uint64_t seq = ++browseSeq_;
        if (kind != BrowseKind::Refresh)
        {
            browsePending_ = true;
            ShowBrowseBusyAsync(seq);
        }
        const auto options = ListOptions();
        std::shared_ptr<lycan::LocalFolderSource> src;
        std::wstring error;
        bool gone = false;
        co_await resume_background();
        try { src = lycan::LocalFolderSource::Open(dir, options); }
        catch (lycan::Error const& e)
        {
            error = e.message().Text();
            gone = e.hr() == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND) || e.hr() == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
        }
        catch (std::exception const& e) { error = FromUtf8(e.what()); }
        co_await resume_ui{dispatcher_};
        if (closing_ || seq != browseSeq_) co_return;   // the user went somewhere else meanwhile
        EndBrowse();
        if (deferredShow_) ActivateWindow();   // a window opened for this folder: nothing is drawn before this function ends, so the home page does not flash

        if (!src)
        {
            lycan::diag::Warn(L"browse: cannot list {}: {}", lycan::diag::Name(dir), error);
            if (kind == BrowseKind::Refresh)
            {
                if (!gone || !folder_ || fileOps_ > 0) co_return;   // a network that does not answer for a moment, or our own renaming: keep what is shown
                const fs::path up = lycan::FolderAbove(dir);
                if (up.empty()) ShowHome();
                else BrowseAsync(up, {}, BrowseKind::Refresh);
            }
            else if (kind == BrowseKind::Start && dir != KnownFolder(FOLDERID_Downloads)) BrowseAsync(KnownFolder(FOLDERID_Downloads), {}, kind);   // the folder of the last time is gone
            else
            {
                UpdateModeUi();
                ShowMessage(lycan::Tr(L"main.cannot_open_folder"), hstring{error});
            }
            co_return;
        }
        if (kind == BrowseKind::Refresh)
        {
            if (!folder_) co_return;
            if (selectAfter_.empty() && folder_->Folder() == src->Folder() && folder_->SameList(*src)) co_return;
            ShowFolder(std::move(src), {}, true);
            co_return;
        }
        if (kind == BrowseKind::Start) browseHistory_.clear();
        else if (kind == BrowseKind::Go)
        {
            const fs::path from = folder_ ? folder_->Folder() : returnFolder_;
            if (from.empty()) browseHistory_.clear();   // up from an archive that was opened directly: what was browsed before it is not "back"
            else if (from != dir) browseHistory_.push_back(from);
        }
        ShowFolder(std::move(src), select, false);
    }

    // Files change behind our back: looked at again when the window becomes active, when a task ends, and with F5.
    // shortcut: no directory watcher (its open handle keeps a USB drive from being ejected); add one when changes must show at once.
    void MainWindow::RefreshFolder()
    {
        if (folder_ && view_ == View::Archive && !browsePending_ && !bandActive_ && !closing_) BrowseAsync(folder_->Folder(), {}, BrowseKind::Refresh);
    }

    void MainWindow::ShowFolder(std::shared_ptr<lycan::LocalFolderSource> src, std::wstring const& select, bool refresh)
    {
        const bool entering = !folder_;
        if (!refresh) CloseQuickLook();
        if (current_)
        {   // an archive was open: it is closed as on the way home
            lycan_app::CloseImagePreview(this);
            lycan_app::CloseAudioPreview(this);
            UnlockArchiveFile();
            current_.reset();
            currentPath_.clear();
            currentCp_ = 0;
            password_.clear();
            passwordVerified_ = false;
        }
        returnFolder_.clear();
        returnSelect_.clear();

        // the same folder again: what was selected and where the list was stays
        std::set<std::wstring> keep;
        double offset = 0;
        if (refresh && tree_)
        {
            for (uint32_t n : SelectedNodes()) keep.insert(tree_->Node(n).name);
            if (auto sv = ListScroller()) offset = sv.VerticalOffset();
        }
        const auto fresh = std::exchange(selectAfter_, {});   // what a file operation has just made
        if (refresh && !fresh.empty()) keep = fresh;

        folder_ = std::move(src);
        tree_ = std::make_shared<lycan::ArchiveTree>(folder_->Entries());
        curNode_ = tree_->Root();
        archiveInfo_.clear();
        thumbSessionKey_.clear();
        if (entering)
        {
            flat_ = false;
            viewMode_ = settings_.viewMode;
            treeWanted_ = settings_.showFolderTree;
            sortKey_ = lycan::SortKey::Name;
            sortAsc_ = true;
        }
        if (!refresh) query_.clear();
        syncingUi_ = true;
        SearchBox().Text(hstring{query_});
        FlatToggle().IsChecked(false);
        TreeToggle().IsChecked(treeWanted_);
        syncingUi_ = false;
        const fs::path dir = folder_->Folder();
        SetWindowTitle(dir.has_filename() ? dir.filename().wstring() : dir.wstring());
        UpdateArchiveIcon();
        if (entering) UpdateExtractButton();
        UpdateTreeVisibility();

        keepOverride_.clear();
        for (uint32_t n : tree_->Children(curNode_)) if (keep.count(tree_->Node(n).name)) keepOverride_.push_back(n);
        if (!refresh) listFxUntil_ = GetTickCount64() + 350;
        RefreshList(!keepOverride_.empty());
        UpdateModeUi();
        if (!refresh && view_ != View::Archive) ShowView(View::Archive);
        NotifyStateChanged(true);

        if (refresh && !fresh.empty())
        {
            for (auto const& it : entries_)
                if (fresh.count(tree_->Node(it.as<LycanZip::EntryRow>().NodeId()).name)) { ActiveList().ScrollIntoView(it); break; }
        }
        else if (refresh && offset > 0)
            dispatcher_.TryEnqueue(Microsoft::UI::Dispatching::DispatcherQueuePriority::Low, [weak = get_weak(), offset] {
                if (auto s = weak.get()) if (auto sv = s->ListScroller()) sv.ChangeView(nullptr, offset, nullptr, true);
            });
        if (!select.empty() && entries_)
            for (auto const& it : entries_)
                if (tree_->Node(it.as<LycanZip::EntryRow>().NodeId()).name == select)
                {
                    ActiveList().SelectedItem(it);
                    ActiveList().ScrollIntoView(it);
                    break;
                }
        if (entering) BuildFolderRootsAsync();
        else SyncFolderTreeAsync();
    }

    // The folder view ends (home page, or an archive takes its place)
    void MainWindow::LeaveFolder()
    {
        EndBrowse();
        RememberBrowseFolder();
        folder_.reset();
        folderPaths_.clear();
        ++folderTreeBuild_;
    }

    void MainWindow::RememberBrowseFolder()
    {
        if (!folder_ || settings_.browseFolder == folder_->Folder().wstring()) return;
        settings_.browseFolder = folder_->Folder().wstring();
        SaveSettings();
    }

    // The parts of the archive view that differ between an archive and a folder
    void MainWindow::UpdateModeUi()
    {
        const bool f = folder_ != nullptr;
        if (!f) EndPathEdit();
        const auto show = [](UIElement const& e, bool on) { e.Visibility(on ? Visibility::Visible : Visibility::Collapsed); };
        show(AddButton(), !f);
        show(MoreButton(), !f);
        show(FolderNewButton(), f);
        show(NavBackButton(), f || !returnFolder_.empty());
        NavBackButton().IsEnabled(f ? !browseHistory_.empty() : !returnFolder_.empty());
        FlatToggle().IsEnabled(!f);
        MacMetaItem().IsEnabled(!f);
        SortPackedItem().IsEnabled(!f);
        if (f)
            for (UIElement e : {EncodingPanel().as<UIElement>(), EncodingStrip().as<UIElement>(), SafetyStrip().as<UIElement>(), SumsStrip().as<UIElement>()}) show(e, false);
        UpdateFolderButtons();
        UpdateToolbarText();
    }

    // In a folder the extract buttons work on the archives that are selected
    void MainWindow::UpdateFolderButtons()
    {
        const auto nodes = folder_ ? SelectedNodes() : std::vector<uint32_t>{};
        const bool extract = !folder_ || AllArchives(nodes);
        ExtractHereButton().IsEnabled(extract);
        ExtractToButton().IsEnabled(extract);
        SelExtractHereButton().Visibility(extract ? Visibility::Visible : Visibility::Collapsed);
        SelExtractToButton().Visibility(extract ? Visibility::Visible : Visibility::Collapsed);
        SelOpenButton().Visibility(nodes.size() == 1 ? Visibility::Visible : Visibility::Collapsed);
        FolderNewButton().IsEnabled(!nodes.empty());
    }

    // ---------------------------------------------------------------- What can be done with the items

    std::vector<fs::path> MainWindow::FolderPathsOf(std::vector<uint32_t> const& nodes) const
    {
        std::vector<fs::path> out;
        for (uint32_t n : nodes) out.push_back(folder_->PathOf(tree_->Node(n).entryIndex));
        return out;
    }

    bool MainWindow::AllArchives(std::vector<uint32_t> const& nodes) const
    {
        const auto paths = FolderPathsOf(nodes);
        return !paths.empty() && std::all_of(paths.begin(), paths.end(), [](fs::path const& p) { return IsArchivePath(p); });
    }

    // Reading a cloud file that is not on this PC downloads it: only when the user asks for that file
    bool MainWindow::OnlineOnly(uint32_t node) const
    {
        const uint32_t i = tree_->Node(node).entryIndex;
        return folder_ && i != lycan::kNoEntry && lycan::LocalFolderSource::OnlineOnly(folder_->Entries()[i].attributes);
    }

    void MainWindow::OpenLocalFile(fs::path const& file)
    {
        if (IsArchivePath(file)) { OpenArchiveChecked(file); return; }   // always in this window: going back leads to the folder again
        lycan::diag::Info(L"browse: open {}", lycan::diag::Name(file));
        if (_wgetenv(L"LYCAN_TEST_NO_OPEN")) return;
        const std::wstring workDir = file.parent_path().wstring();
        SHELLEXECUTEINFOW sei{sizeof(sei)};
        sei.hwnd = Hwnd();
        sei.lpFile = file.c_str();
        sei.lpDirectory = workDir.c_str();
        sei.nShow = SW_SHOWNORMAL;
        if (!ShellExecuteExW(&sei) && GetLastError() == ERROR_NO_ASSOCIATION)
            ShellExecuteW(Hwnd(), L"openas", file.c_str(), nullptr, workDir.c_str(), SW_SHOWNORMAL);
    }

    void MainWindow::ExtractFolderSelection(fs::path const& dest, std::optional<lycan::ExtractMode> mode)
    {
        const auto nodes = SelectedNodes();
        if (!AllArchives(nodes)) return;
        for (auto const& p : FolderPathsOf(nodes))
        {
            QuickJob job;
            job.archive = p;
            job.dest = dest;
            job.mode = mode;
            quickQueue_.push_back(std::move(job));
        }
        RunQuickQueue();
    }

    void MainWindow::ExtractFolderSelectionTo()
    {
        const auto nodes = SelectedNodes();
        if (!AllArchives(nodes)) return;
        lycan::LaunchRequest req;
        req.action = lycan::LaunchAction::ExtractTo;
        req.paths = FolderPathsOf(nodes);
        ExtractToRequestAsync(std::move(req));
    }

    // The selection bar of a folder: the same as a double click on the item
    void MainWindow::OnSelOpenClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&)
    {
        const auto nodes = SelectedNodes();
        if (nodes.size() == 1) OpenNode(nodes[0]);
    }

    void MainWindow::OnFolderNewClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&)
    {
        const auto nodes = SelectedNodes();
        if (folder_ && !nodes.empty()) StartCompress(FolderPathsOf(nodes));
    }

    void MainWindow::AddFolderMenuItems(MenuFlyout const& fly, std::vector<uint32_t> const& nodes)
    {
        auto add = [&](hstring const& text, std::function<void()> fn, hstring const& accel = {}, const wchar_t* glyph = nullptr) {
            MenuFlyoutItem item;
            item.Text(text);
            if (!accel.empty()) item.KeyboardAcceleratorTextOverride(accel);
            if (glyph) item.Icon(MenuIcon(glyph));
            item.Click([fn = std::move(fn)](auto&&, auto&&) { fn(); });
            fly.Items().Append(item);
        };
        auto sep = [&] { fly.Items().Append(MenuFlyoutSeparator{}); };
        const bool archives = AllArchives(nodes);
        const auto paths = FolderPathsOf(nodes);
        if (nodes.size() == 1)
        {
            auto const& n = tree_->Node(nodes[0]);
            const bool image = !n.isDir && lycan_app::CanPreviewImage(n.name), audio = !n.isDir && lycan_app::IsPreviewableAudioName(n.name);
            if (n.isDir) add(lycan::Tr(L"main.open_folder"), [this, p = paths[0]] { BrowseAsync(p, {}, BrowseKind::Go); }, L"Enter", L"\uE838");
            else
            {
                if (image) add(lycan::Tr(L"main.open_image_preview"), [this, id = nodes[0], f = folder_] { if (f == folder_) PreviewNode(id); }, L"Alt+P", L"\uE91B");
                if (audio) add(lycan::Tr(L"main.open_audio_preview"), [this, id = nodes[0], f = folder_] { if (f == folder_) PreviewAudio(id); }, L"Alt+Shift+P", L"\uE8D6");
                add(archives ? lycan::Tr(L"main.open_archive") : lycan::Tr(L"main.open_with_associated_app"), [this, p = paths[0]] { OpenLocalFile(p); }, {}, L"\uE8A7");
            }
            sep();
        }
        if (archives)
        {
            add(lycan::Tr(L"main.menu_extract_here"), [this] { ExtractFolderSelection({}, std::nullopt); }, L"Ctrl+E", L"\uE896");
            add(lycan::Tr(L"main.extract"), [this] { ExtractFolderSelectionTo(); }, L"Ctrl+Shift+E", L"\uE896");
        }
        add(lycan::Tr(L"main.new_archive"), [this, paths] { StartCompress(paths); }, {}, L"\uE7B8");
        add(lycan::Tr(L"main.calculate_hash_values"), [this, paths] { HashRequestAsync(paths, false); }, {}, L"\uE7C3");
        sep();
        AddFileOpMenuItems(fly, paths, true, nodes.size() == 1 && tree_->Node(nodes[0]).isDir ? paths[0] : fs::path(), true);
        sep();
        add(lycan::Tr(L"main.copy_path"), [this, nodes, f = folder_] { if (f == folder_) CopyPaths(nodes); }, L"Ctrl+Shift+C", L"\uE8C8");
        if (nodes.size() == 1)
        {
            add(lycan::Tr(L"main.show_explorer"), [p = paths[0]] {
                if (PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(p.c_str()))
                {
                    SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
                    ILFree(pidl);
                }
            }, {}, L"\uE8DA");
            add(lycan::Tr(L"main.properties"), [this, nodes, f = folder_] { if (f == folder_) ShowProperties(nodes); }, L"Alt+Enter", L"\uE946");
        }
    }

    // ---------------------------------------------------------------- The tree of folders on the left

    TreeViewNode MainWindow::MakeFolderNode(fs::path const& path, std::wstring const& label, int32_t depth, std::wstring const& iconKey, const wchar_t* glyph)
    {
        if (folderPaths_.empty()) folderPaths_.emplace_back();   // id 0 is the archive of the other tree
        const uint32_t id = static_cast<uint32_t>(folderPaths_.size());
        folderPaths_.push_back(path);
        auto row = make<implementation::EntryRow>(id, hstring{label}, hstring{}, hstring{}, hstring{}, hstring{}, true, false, false);
        row.SetTreeDepth(depth);
        if (!iconKey.empty()) get_self<implementation::EntryRow>(row)->SetIconKey(iconKey, glyph);
        ApplyShellIcon(row);
        TreeViewNode tn;
        tn.Content(row);
        tn.HasUnrealizedChildren(true);   // whether there are folders inside is only looked at when it is opened
        treeNodes_[id] = tn;
        if (!iconKey.empty()) RequestShellIcon(iconKey);
        return tn;
    }

    // The places people keep files in, and the drives
    fire_and_forget MainWindow::BuildFolderRootsAsync()
    {
        auto strong = get_strong();
        const uint32_t build = ++folderTreeBuild_;
        FolderTree().RootNodes().Clear();
        treeNodes_.clear();
        folderPaths_.clear();
        struct Root { fs::path path; std::wstring label, iconKey; const wchar_t* glyph; };
        std::vector<Root> roots;
        std::erase_if(shellIconCache_, [](auto const& kv) { return kv.first.starts_with(lycan_app::kIconOfPath); });   // another disk can have the letter now
        co_await resume_background();
        const auto label = [](fs::path const& p) {
            SHFILEINFOW info{};
            if (SHGetFileInfoW(p.c_str(), 0, &info, sizeof info, SHGFI_DISPLAYNAME) && info.szDisplayName[0]) return std::wstring(info.szDisplayName);   // the name Explorer shows, in the language of Windows
            return p.has_filename() ? p.filename().wstring() : p.wstring();
        };
        const auto isRemote = [](fs::path const& p) { return p.root_path().wstring().size() != 3 || GetDriveTypeW(p.root_path().c_str()) == DRIVE_REMOTE; };
        struct Place { KNOWNFOLDERID const* id; const wchar_t* glyph; };
        for (auto const& k : {Place{&FOLDERID_Desktop, L"\uE7F4"}, Place{&FOLDERID_Documents, L"\uE8A5"}, Place{&FOLDERID_Downloads, L"\uE896"},
                              Place{&FOLDERID_Pictures, L"\uE91B"}, Place{&FOLDERID_Music, L"\uE8D6"}, Place{&FOLDERID_Videos, L"\uE714"}})
            if (const fs::path p = KnownFolder(*k.id); !p.empty()) roots.push_back({p, label(p), isRemote(p) ? std::wstring(L"<dir>") : lycan_app::kIconOfPath + p.wstring(), k.glyph});
        const DWORD drives = GetLogicalDrives();
        for (int i = 0; i < 26; ++i)
            if (drives & (1u << i))
            {
                const std::wstring root{static_cast<wchar_t>(L'A' + i), L':', L'\\'};
                // a network drive that does not answer would hold everything up: only its letter
                const UINT type = GetDriveTypeW(root.c_str());
                if (type == DRIVE_REMOTE) roots.push_back({root, root.substr(0, 2), lycan_app::kIconNetDrive, L"\uE8CE"});
                else roots.push_back({root, label(root), lycan_app::kIconOfPath + root, type == DRIVE_REMOVABLE ? L"\uE88E" : type == DRIVE_CDROM ? L"\uE958" : L"\uEDA2"});
            }
        co_await resume_ui{dispatcher_};
        if (closing_ || !folder_ || build != folderTreeBuild_) co_return;
        for (auto const& r : roots) FolderTree().RootNodes().Append(MakeFolderNode(r.path, r.label, 0, r.iconKey, r.glyph));
        SyncFolderTreeAsync();
    }

    Windows::Foundation::IAsyncAction MainWindow::RealizeFolderChildrenAsync(TreeViewNode tn)
    {
        auto strong = get_strong();
        if (!folder_ || !tn.HasUnrealizedChildren()) co_return;
        const uint32_t build = folderTreeBuild_, id = FolderNodeId(tn);
        const fs::path dir = folderPaths_.at(id);
        const auto options = ListOptions();
        std::vector<FolderItem> items;
        co_await resume_background();
        try { items = FolderItems(*lycan::LocalFolderSource::Open(dir, options)); } catch (...) {}   // no access: a folder without folders
        co_await resume_ui{dispatcher_};
        if (closing_ || build != folderTreeBuild_ || !tn.HasUnrealizedChildren()) co_return;   // (someone else was faster)
        const int32_t depth = static_cast<int32_t>(tn.Depth()) + 1;
        for (auto const& i : items) tn.Children().Append(MakeFolderNode(dir / i.name, i.name, depth, i.iconKey));
        tn.HasUnrealizedChildren(false);
    }

    // Only what is different changes: the other nodes stay open
    void MainWindow::SetFolderChildren(TreeViewNode const& tn, std::vector<FolderItem> const& items)
    {
        const fs::path dir = folderPaths_.at(FolderNodeId(tn));
        const int32_t depth = static_cast<int32_t>(tn.Depth()) + 1;
        const auto children = tn.Children();
        const auto nameAt = [&](uint32_t i) { return folderPaths_.at(FolderNodeId(children.GetAt(i))).filename().wstring(); };
        const std::function<void(TreeViewNode const&)> forget = [&](TreeViewNode const& n) {
            for (auto const& c : n.Children()) forget(c);
            treeNodes_.erase(FolderNodeId(n));
        };
        std::set<std::wstring> wanted;
        for (auto const& i : items) wanted.insert(i.name);
        for (uint32_t i = children.Size(); i-- > 0;)
            if (!wanted.count(nameAt(i))) { forget(children.GetAt(i)); children.RemoveAt(i); }
        for (uint32_t i = 0; i < items.size(); ++i)   // (both are in the same order)
            if (i >= children.Size() || nameAt(i) != items[i].name) children.InsertAt(i, MakeFolderNode(dir / items[i].name, items[i].name, depth, items[i].iconKey));
    }

    // Folders were made, moved or deleted in `dirs`: the nodes that have been opened are listed again
    fire_and_forget MainWindow::RelistTreeAsync(std::vector<fs::path> dirs)
    {
        auto strong = get_strong();
        const uint32_t build = folderTreeBuild_;
        const auto options = ListOptions();
        for (auto const& dir : dirs)
        {
            std::vector<FolderItem> items;
            bool listed = false;
            co_await resume_background();
            try { items = FolderItems(*lycan::LocalFolderSource::Open(dir, options)); listed = true; } catch (...) {}
            co_await resume_ui{dispatcher_};
            if (closing_ || !folder_ || build != folderTreeBuild_) co_return;
            if (!listed) continue;
            std::vector<TreeViewNode> nodes;   // (a folder can be there twice: below "Documents" and below its drive)
            for (auto const& [id, tn] : treeNodes_)
                if (!tn.HasUnrealizedChildren() && lycan::IsSameOrBelow(folderPaths_.at(id), dir) && lycan::IsSameOrBelow(dir, folderPaths_.at(id))) nodes.push_back(tn);
            for (auto const& tn : nodes) SetFolderChildren(tn, items);
        }
        SyncFolderTreeAsync();
    }

    // The tree follows the folder that is shown: from the deepest node that is there already down to the folder
    fire_and_forget MainWindow::SyncFolderTreeAsync()
    {
        auto strong = get_strong();
        const uint32_t build = folderTreeBuild_, sync = ++folderTreeSync_;
        if (!folder_ || treeNodes_.empty()) co_return;
        const fs::path target = folder_->Folder();
        TreeViewNode at{nullptr};
        size_t best = 0;
        for (auto const& [id, tn] : treeNodes_)
        {
            const size_t len = folderPaths_.at(id).wstring().size();
            if (len > best && lycan::IsSameOrBelow(target, folderPaths_.at(id))) { best = len; at = tn; }
        }
        if (!at)
        {   // a network share: it gets a root of its own
            const fs::path root = [&] { fs::path p = target; for (fs::path up = lycan::FolderAbove(p); !up.empty(); up = lycan::FolderAbove(p)) p = up; return p; }();
            at = MakeFolderNode(root, root.wstring(), 0, lycan_app::kIconShare, L"\uE968");
            FolderTree().RootNodes().Append(at);
        }
        while (!lycan::IsSameOrBelow(folderPaths_.at(FolderNodeId(at)), target))
        {
            co_await RealizeFolderChildrenAsync(at);
            if (closing_ || build != folderTreeBuild_ || sync != folderTreeSync_) co_return;
            TreeViewNode next{nullptr};
            for (auto const& c : at.Children())
                if (lycan::IsSameOrBelow(target, folderPaths_.at(FolderNodeId(c)))) { next = c; break; }
            if (!next)
            {   // a hidden folder on the way: it gets its node, so that the tree can follow
                fs::path step = target;
                while (!lycan::IsSameOrBelow(folderPaths_.at(FolderNodeId(at)), lycan::FolderAbove(step))) step = lycan::FolderAbove(step);
                next = MakeFolderNode(step, step.filename().wstring(), static_cast<int32_t>(at.Depth()) + 1);
                at.Children().Append(next);
            }
            at.IsExpanded(true);
            at = next;
        }
        // the folders inside changed since the tree looked: list them again
        if (!at.HasUnrealizedChildren() && lycan::IsSameOrBelow(folderPaths_.at(FolderNodeId(at)), target))
        {
            SetFolderChildren(at, FolderItems(*folder_));
        }
        // (as in ExpandTreeTo: the selection waits until the control is loaded)
        dispatcher_.TryEnqueue(Microsoft::UI::Dispatching::DispatcherQueuePriority::Low, [weak = get_weak(), at, build, sync] {
            auto s = weak.get();
            if (!s || !s->folder_ || build != s->folderTreeBuild_ || sync != s->folderTreeSync_ || !s->FolderTree().IsLoaded()) return;
            s->syncingUi_ = true;
            s->FolderTree().SelectedNode(at);
            if (auto list = ListInside(s->FolderTree())) { list.UpdateLayout(); list.ScrollIntoView(at); }   // the folder can be far below the places and drives
            s->syncingUi_ = false;
        });
    }

    void MainWindow::OpenFolderNode(uint32_t id)
    {
        if (folder_ && id < folderPaths_.size()) BrowseAsync(folderPaths_[id], {}, BrowseKind::Go);
    }
}
