# Changelog

All notable changes to LycanZip are listed here, one section per version. Versions follow
[Semantic Versioning](https://semver.org/): from 1.0 on, the settings files (`settings.ini`, `presets.ini`) and the command line
stay compatible within a major version. Release notes are taken from this file.

## 1.5.2 (2027-01-01)

- File name encoding menu: Big5-UAO (Unicode-At-On) can be chosen for old Taiwanese archives whose names have Japanese kana, Simplified Chinese or rare characters that are shown as blanks or boxes. It is not detected automatically. The command line has `--encoding big5-uao`.
- Up (also Backspace and Alt+Up) at the top of an archive goes to the folder the archive is in, also when it was opened from File Explorer.
- Opening an archive no longer plays a sound.
- File Explorer context menu: a folder has "Open" in its LycanZip menu, and the empty area of a folder window or the desktop has "Open in LycanZip". Both show that folder in LycanZip, in a window of its own. They can be switched off in Settings > File Explorer. The command line has `LycanZip.exe --browse <folder>`.
- A comic book archive that was opened in the reading mode (or any archive opened with Shift or "Image preview") has "Show file list" in the toolbar and the menu of the preview: it closes the preview and shows the files of the archive. "Open" in the context menu always shows the file list; a double-click still opens the reading mode.
- Toolbar: with one of the Add, Preview, View and More menus open, one click on another of them switches to it. Before, the first click only closed the open menu.
- ZIP files with an AES password longer than 99 characters (7-Zip 26.07 can make them) can be opened. For a new ZIP the limit stays 99, so that other programs can open it, and the New archive page now says so while you type.
- 7-Zip engine updated from 26.06 to 26.07, which fixes bugs and vulnerabilities, among them in damaged WIM and ISO files.
- Built with Visual Studio 2026 (MSVC 14.52). The Microsoft Store package now carries the Visual C++ runtime files itself, like the installer and the zip packages.
- Fixed: the small window of the context menu actions is now as high as its content. With several archives at once, the options and the Done button could be outside the window.
- Fixed: when many archives were opened at once and the first window took long to appear, the question how many to open was left out and all of them were opened.
- Fixed: "Extract here" lost its accent color while the mouse was over it or its arrow, and a selected item in the icon and list views lost its colored frame while the mouse was over it.

## 1.5.1 (2026-12-27)

- File name encoding menu: CP850 (Western European, DOS) and CP437 (US, DOS) can be chosen for old archives with Spanish, Portuguese, French or German names that are shown garbled. They are not detected automatically. The command line has `--encoding cp850` / `cp437`.
- Zstandard library updated from 1.5.7 to 1.6.0, which fixes memory errors, one of them when a compression with several threads is cancelled.

## 1.5.0 (2026-12-26)

- Browse folders: the button on the start page shows the drives and folders of the PC in the same window as archives, with the same list, preview pane and Quick Look. Archives open in place, and Back returns to the folder. Copy, cut, paste, drag and drop, rename, new folder and delete (to the Recycle Bin) are done by Windows itself, so File Explorer can undo them; Shift+Delete, or a drive without a Recycle Bin, deletes permanently after a question; dropping files on an archive adds them to it. A click on the path bar (or Alt+D) shows the full path as text to copy or type over, and Enter goes there; the folder tree and the path bar have "Copy path" in their context menu. Drives, Desktop, Downloads and other folders with an icon of their own show it.
- ZIP archive comments: add, edit or remove the comment of a ZIP from the archive information dialog, and give a new ZIP a comment on the New archive page. Only the end of the file is rewritten, so the change is instant even for large archives. Comments are saved as UTF-8; older comments in a local code page are shown in the encoding of the file names. A ZIP keeps its comment when it is changed or repacked as a ZIP. Split, read-only and damaged archives are not changed, and the dialog says why. `lycanzip-cli.exe comment <archive> [--set <text> | --file <path> | --clear]` and `a --comment` / `--comment-file` do the same from the command line.
- More legacy file name encodings: KOI8-R (old Unix and Linux archives in Russian), CP857 (Turkish) and Windows-874 (Thai) are detected automatically and can be chosen in the file name encoding menu, or with `--encoding koi8r` / `cp857` / `cp874`. Thai names were taken for Chinese or Cyrillic before, and Turkish names in capitals (`İSTANBUL`) for Japanese.
- HEIC and AVIF photos open much faster, and no longer hold each other up: a photo is decoded once for the preview pane, the preview window and the thumbnails instead of once for each.
- Picture preview: the thumbnail strip shows the whole picture, upright ones too (they were cut to a wide slice), and is sharp on scaled displays.
- Fixed: "Check now" in Settings > About said that a new version was available but offered no way to get it (the notice with the button is on the start page, hidden behind the settings). The About page now shows "Install now" (installed copy) or "Download page" (zip and portable) next to the result, or the winget / scoop command.
- Fixed: reading mode with two pages side by side in a book that has two-page pictures. Going back could leave out pages, quick page turns and a click on a thumbnail could put the wrong pages together, and the arrow keys did not turn the page on a wide picture. The spreads are now the same in both directions, both pages are marked in the thumbnail strip, and pages fit the window by default.
- Fixed: "Add recovery data (PAR2)" and "Create a checksum file for the new archive" could be chosen on the Convert archive page, but neither file was made. Both are made now, also for split archives.
- Fixed: LycanZip could crash while it closed: after "Cancel tasks and close", or after a question or a cancelled calculation of the context menu's "Calculate and save" command.
- Fixed: on a PC with a Western system language, Spanish and Portuguese names in an old zip (`Año`, `Ação`) could be taken for Traditional Chinese (Big5) and shown garbled.
- Fixed: in a maximized window the content of some settings tabs (Compression, View) sat to the right instead of in the middle.
- Interface texts in English and Traditional Chinese revised: one name for each feature, and the terms Windows uses.

## 1.4.0 (2026-12-21)

- PAR2 recovery data: "Add recovery data (PAR2)" on the New archive page (5, 10, 20 or 30 % of the archive; also used by the context menu's Compress commands) writes one file, `name.zip.par2`, next to the archive. When an archive fails its test, cannot be opened or cannot be extracted and recovery data sits next to it, the task card or the message offers "Repair with recovery data (PAR2)"; the damaged file goes to the Recycle Bin. `.par2` files get "Verify the recovery data with LycanZip" in the context menu, and `lycanzip-cli.exe par create|verify|repair` does the same on the command line. The PAR2 work is done by [par2cmdline-turbo](https://github.com/animetosho/par2cmdline-turbo) 1.5.0 (GPL-2.0-or-later), shipped as `par2.exe` and run as a separate program; its source archive is attached to this release.
- BLAKE3 hash values, next to CRC-32, MD5 and the SHA family: in the hash dialog for files, folders and the content of archives, and in `lycanzip-cli.exe hash -a blake3`. It uses the official C implementation of BLAKE3, with SSE2 / SSE4.1 / AVX2 / AVX-512 where the processor has them.
- Fixed: a split archive with a volume missing (`name.7z.002` gone) passed the integrity test and opened as a single joined file. It now fails with a message that names the missing volume.
- Checksum files: `.b3` and `B3SUMS` files (as written by `b3sum`) are read and checked as BLAKE3 (`.b3` files also get "Verify the checksum file" in the context menu), and "Save as a checksum file" writes a `.b3` file when BLAKE3 is chosen and none of SHA-256, SHA-384 and SHA-512 is. A 64-digit value in any other checksum file is still read as SHA-256; a `BLAKE3 (name) = value` line names its algorithm itself.
- Two new interface languages: Portuguese (Brazil) and Russian. Russian texts use its three plural forms (1 файл, 2 файла, 5 файлов).
- Cyrillic file names in old zip and tar archives: CP866 (what zip tools of a Russian system write) and Windows-1251 are detected automatically and can be chosen in the file name encoding menu, or with `--encoding cp866` / `cp1251` in `lycanzip-cli.exe`. Names of a Western, Greek or Hebrew system are not taken for Cyrillic.
- The split size of a new archive also accepts a decimal comma (`1,5 GB`), as the hint shows in several languages, and Russian units (`МБ`, `ГБ`).
- The list font size also offers 18, 20 and 24 px (Settings > View); the folder tree follows up to 18 px and the columns widen with the font (asked for in issue #1).
- Fixed: on the New archive page a long "Sources" title (Russian, Portuguese, French) was broken in the middle of the word; the add buttons now go under it when both do not fit.

## 1.3.1 (2026-12-02)

- Fixed: closing the window after creating an archive could trigger an unhandled teardown exception in the preview pane destructor, causing LycanZip to report "closed unexpectedly last time" on the next launch.

## 1.3.0 (2026-12-02)

- Zstandard (`.zst`, `.tar.zst`, `.tzst`) read and write support via bundled `libzstd`: create, open, test, extract, and convert Zstandard archives in the app, New Archive page, and `lycanzip-cli.exe`.
- One-click archive normalize / clean: strips OS junk (`.DS_Store`, `__MACOSX`, `Thumbs.db`), unwraps a redundant single top-level folder, and upgrades legacy-encoding ZIP file names to UTF-8 in one step, copying untouched compressed entries without recompression and skipping archives that are already clean.
- Spacebar Quick Look & full PDF reading mode: press Spacebar on an item in an archive to open an instant preview overlay for images, text, audio, and PDFs (with continuous scrolling, zoom, and page jump), unified viewer hand-off, and a fix for background CPU usage lingering on exit after previewing PDF files.
- Webtoon / vertical continuous scroll reading mode: read tall strips and comics continuously top-to-bottom inside the image preview.
- Redesigned New Archive page: compact one-screen layout with a Smart Store estimation bar, drag-and-drop archive adding (dropping an archive adds it to the new archive instead of opening it), and `Ctrl+V` file pasting.
- Redesigned Settings page: Windows 11-style left navigation rail (collapsing to an icon rail on narrow windows), grouped cards with dividers, tooltips for descriptions, a collapsed Advanced Options section in Compression, a brand hero card in About, and upgraded `Ctrl+F` search that indexes tooltips and opens collapsed sections automatically.
- Interface & usability polish: refined visual hierarchy and tighter margins, customizable list font size (`12` / `14` / `16` px), copy folder tree action, safety banner details dialog, consistent downward button menus, and fixed toolbar button text clipping.
- Microsoft Store integration guidance: clearer default-apps setup instructions in the Store welcome window and a prompt to restore registrations on non-Store copies after uninstalling the Store version.
- Fixed: replacing an existing archive could lose both the old and the new file when the new one could not be put in its place (for example while a virus scanner held it). The old archive now stays until the new one replaces it.
- Fixed: replacing a split archive with one that has fewer volumes left the old extra volumes behind, and opening the new set joined them to it.
- Opening a small `.tar.gz`, `.tar.xz` or `.tar.bz2` that would unpack to a suspicious size (over 1 GB and about 500 times the archive) no longer fills the temporary folder: the archive is shown as the single compressed file it is, and extracting the `.tar` from it asks first as usual.
- A picture whose text blocks unpack to very much text can no longer make the information panel of the preview use up the memory.
- Checksum files: a name that points outside the folder of the checksum file (an absolute path, a network path such as `\\server\share`, or `..`) is not looked at and counts as missing, as in 7-Zip. Before, checking such a file could connect to the server it names.
- Trusting the certificate of the Windows 11 menu runs `certutil.exe` from the Windows system folder only.
- Fixed: the right-click menu could not pass a drive root (`C:\`) correctly to LycanZip, and an unexpected error in the menu can no longer take File Explorer down with it. The menu is also built once per selection instead of three times.
- Repacking into split volumes marks every volume as downloaded, not only the first one, when the original archive was.
- A copied saved password stays out of the Windows clipboard history and is not synced to other devices. Resetting the forgotten master password also forgets the passwords typed during this run.
- Extracting does not write through a file or link that appears at the destination while it runs. Very tall pictures are shown at a size the graphics card can display, and pictures over the size limit of the preview are not converted when saved in another format either.
- Smaller fixes: the settings, presets and checksum files are never briefly missing while they are saved; importing a password list checks its size before reading it and is fast with very long lists.

## 1.2.0 (2026-11-20)

- The installer and zip versions can put their entries in the new top-level Windows 11 menu. They bring a small menu package signed with LycanZip’s own certificate: switching the Windows 11 menu on in Settings (File Explorer) first explains what trusting that certificate means, then Windows asks once for administrator rights. With Developer Mode on, nothing has to be trusted. The menu has a single LycanZip entry for files, folders and archives, as in the Store version.
- Folders that need administrator rights, such as Program Files: extracting there (also by dragging out of LycanZip), compressing into them, changing an archive kept there, checksum files and pictures saved from the preview now work after Windows asks for the rights once, the same way File Explorer does. Before, they failed with “Access denied”.
- Hidden direction marks in file names (they can make a program look like a document) are shown as visible markers in the list, the folder tree and the path bar, and a bar warns when an archive has disguised names such as `invoice.pdf.exe` or unsafe paths.
- Faster to open an archive while LycanZip is already running, a single archive no longer waits for others, and windows appear only once they are drawn.
- A more compact list: rows of 24 pixels, column dividers always visible with a resize cursor, and a tighter icon view with the checkbox inside the selection frame.
- Folder tree: less space on the left, a double click opens or closes a folder, and a tip shows names that do not fit.
- The 7-Zip engine is updated to 26.06, which fixes some bugs and vulnerabilities and reads split files made by the Linux `split` command better.

## 1.1.1 (2026-11-01)

- Fixed: a zip whose file names have the UTF-8 mark could show and extract some of them wrongly. Names whose accented letters also exist in the old DOS code page 437 (Café, München, España) were taken for names in a legacy code page and decoded again, and the archive offered an upgrade it did not need.

## 1.1.0 (2026-11-01)

- Five more interface languages: Japanese, Korean, German, Spanish and French. When the interface language differs from the language of Windows, the text is drawn with the fonts of the interface language (for example Japanese kanji forms on a Chinese Windows).
- Convert an archive to another format (More options, or "Convert archive format..." in the File Explorer menu, off by default; several archives at once): the format, template, level and volumes are chosen as for a new archive, the password is kept unless you choose otherwise, and the new archive is tested. The original stays; the finished card offers to delete it.
- Remove the password of a zip or 7z archive: it is packed again without the password and replaces the archive only after the new one passes the integrity test.
- Upgrade an old zip or tar whose file names are in a legacy code page: the names are stored in UTF-8, after a preview of how they will look (the encoding can be changed there); the data is copied as it is.
- New zip archives always store file names outside ASCII in UTF-8 and mark them. Before, a name that fit the code page of the PC (Big5 on a Chinese Windows, for example) was stored in that code page without a mark and looked garbled on a PC with another language.
- Changing an old zip whose names have no UTF-8 mark (adding, deleting, renaming) no longer writes the untouched names again; a tar asks first, because all its names are written again.
- Password manager: the passwords that worked in this session, and saved passwords, are tried before you are asked. Saved passwords are encrypted for your Windows account and managed in a new Passwords tab of the settings (add, edit, import, export), with an optional master password that keeps them locked until it is entered once per run. A new archive can take a saved password.
- Reading mode of the picture preview: a whole book in order across folders, two pages side by side, right to left, the page remembered per book; comic book archives (`.cbz`, `.cbr`, `.cb7`, `.cbt`) open in it.
- Preview pane under the folder tree (pictures, text, PDF, audio), with a larger window that follows the selection; shorter rows in the folder tree.
- Search in the settings (Ctrl+F): finds the setting cards of every tab, also by their English words when the interface is in another language.
- Context menus no longer keep a sizing or busy cursor when they open under a mouse that does not move.

## 1.0.0 (2026-10-26)

The first public version. The 0.x versions before it went only to a small group of testers; what they changed is summed up here.

- Open and browse: zip, 7z, rar (extract only), tar, gz, xz, bz2, zst, iso, cab and everything else the 7-Zip engine reads, including split archives (`.7z.001`, `.part1.rar`, `.z01`) and `.tar.gz` style archives (opened as one tar). Folder tree, breadcrumb, details / list / icon views with thumbnails, search, band selection, sortable columns (ratio, encryption, method and CRC on request).
- Previews without extracting: pictures with a thumbnail strip, EXIF orientation and animated GIF / WebP (save in another format, set as the desktop picture); an audio player with tags, technical information and playback modes. Hold Shift to go straight to the picture preview.
- Old zip and tar archives: Big5, GBK, Shift-JIS, EUC-KR and UTF-8 file names are detected automatically, or chosen by hand.
- Create zip, 7z, tar, tar.gz, tar.xz, tar.bz2 and ISO images: templates, levels, solid blocks, split volumes, AES-256, encrypted file names in 7z, smart storing of files that are compressed already, and checksum files written next to the archive.
- Change archives in place (zip, 7z, tar): add with update modes (replace, update, freshen, sync), delete, rename, make folders, edit a file and put it back. Unchanged items are copied without being recompressed, and nothing is touched when a change fails.
- Extract: smart extraction (one root folder goes in directly, several items get a folder named like the archive), per-file conflict handling, damaged files kept with what could be read. Drag files and folders out to File Explorer while they are unpacked (also from solid 7z archives, in one pass).
- Checksums: CRC-32, MD5, SHA-1, SHA-256, SHA-384 and SHA-512 for files, folders and the content of archives; verify `.sha256`, `.md5`, `.sfv` and similar files, also against the content of an archive; "Look up on VirusTotal" opens the page of a SHA-256 (only the hash is sent).
- Safety: unsafe paths, reserved device names and NTFS streams are refused or renamed, links are never followed or created, the "downloaded from the internet" mark (Mark of the Web) of an archive is passed to every file that comes out of it (also when dragged out), unusually large extractions are asked about (also when an archive lies about its sizes), files that run code are asked about before they are opened, archives can be scanned by the installed antivirus (AMSI), and only the bundled, checked `7z.dll` is loaded.
- Windows integration: File Explorer context menu (classic and, in the Microsoft Store version, the new Windows 11 menu), right-drag menu, file types (for the current user only, and only when you switch them on). A welcome window at the first start sets the look, the views and the integration.
- Three ways to install: the Microsoft Store, an installer (per user, no administrator rights, can update itself with a signed update) and zip / portable packages; winget. When the Store version is installed it provides the menus and file types, and the other copies switch their own off.
- Themes (light, dark, high contrast), accent colours, sounds, short animations (they follow the Windows setting), English, Traditional Chinese and Simplified Chinese.
- A command-line tool, `lycanzip-cli.exe` (create, list, extract, test, change, hashes, checksums, scan).
- Nothing is collected. The only network request is an optional check for a new version, off by default.
- Built on the 7-Zip 26.05 engine and the Windows App SDK 2.5.
