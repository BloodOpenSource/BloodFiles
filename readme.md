# BloodFiles

A from-scratch port of [files-community/Files](https://github.com/files-community/Files)
(the Windows Files app, reference commit `7bf22234d`) to the
[Blood](https://github.com/anomalyco/blood) language, targeting Windows with
Blood 0.0.26.

BloodFiles implements the Files domain model, filesystem operations, archives,
search, sorting/grouping, tags, previews, properties, Git integration, action
registry, settings/session persistence, a full command-line interface and a
WinUI-inspired desktop window in ~19,600 lines of Blood and C. Windows-only
pieces (shell operations, Recycle Bin, ACLs, Authenticode, icons, drives, WSL,
network locations) live in a small C FFI shim (`native/win_fs.c`,
`native/win_shell.c`).

## Quick start

```sh
# Windows: LLVM/Clang + Blood 0.0.26 on PATH
source ~/.capy/work/blood-env.sh

blood check                                  # type/ownership/effect check
blood lint                                   # 0 findings
blood test                                   # 62 tests (unit, module, headless UI)
blood build bloodfiles.app.main -o build/bloodfiles.exe

./build/bloodfiles.exe                       # open the desktop window (Home)
./build/bloodfiles.exe ui "C:\Users"         # open the desktop window at a path
./build/bloodfiles.exe help                  # CLI reference
./build/bloodfiles.exe doctor                # self-check native shims and paths
```

## Desktop UI

`bloodfiles.exe` (or the GUI-subsystem `BloodFiles Desktop.exe` built by the
release script) opens a 1280x800 desktop window with:

- **Tab bar** — multiple tabs, active tab highlighting, close and new-tab buttons.
- **Multi-window** — `New window` (`Ctrl+N`/`NewWindow` action/`window` CLI)
  and the context-menu `Open in new window` action launch a separate
  BloodFiles process window at the target path. Windows keep independent tabs
  and state; the shared `session.json` is last-writer-wins.
- **Session persistence** — restores tabs, active tab, layout, sidebar/info/preview/
  dual-pane state, theme and recent/pinned lists from `session.json` on launch,
  and saves settings, tags and session after navigation, tab and action changes.
- **Live folder refresh** — the active tab's directory watcher is polled once a
  second; created/modified/deleted entries refresh the listing, Home widgets and
  preview while preserving selection by path.
- **Navigation toolbar** — back/forward/up/home/refresh, breadcrumb path bar
  with an editable path field (Edit button or the `EditPath` action; resolves
  absolute/relative paths, aliases and `%ENV%` variables), live search field
  with Go, layout/sort/group cycle buttons, navigation/info/preview/dual pane
  toggles, command palette, settings and theme switch. Toolbar and status bar
  visibility follow their settings; the window title tracks the active tab.
- **Action bar** — New folder/file, Copy/Cut/Paste, Rename, Delete, Compress,
  Extract, Undo/Redo and a live selected-item count.
- **Navigation pane** — Home, Gallery, drives, known folders, libraries,
  Recycle Bin, tags, network, WSL and custom aliases.
- **Home** — widgets for Quick Access (deduplicated color-coded tile grid),
  Recent files, drives, network locations and tags.
- **File view** — Details/List rows (selection checkbox, native shell icon with
  kind-dot fallback, name, modified/created time, type, sync status, git status,
  size and other configured columns; the Details header and rows honor column
  visibility/order settings with context-aware Path, Git, tag and Recycle Bin
  columns) and Cards/Grid tiles, grouped headers, empty and error states, plus a right-click
  context menu (Open, Open in new tab, Open in new window, Preview, Copy, Cut,
  Paste, Rename, Delete, Compress, Extract, Copy path, Create shortcut, Pin to
  sidebar, Add stream, Properties, Windows menu, image actions). In ungrouped Details/List views, rows
  can be dragged onto folder rows to move the selected items into that folder.
  Details/List/Cards/Grid render the first 400 items with a `Showing X of Y`
  footer and **Load more** button that raises the limit by 400 (incremental
  loading rather than full row virtualization).
  Renaming a single item in Details/List/Cards/Grid uses an inline name field
  (Enter or blur commits, Escape cancels, validation errors stay in the field);
  multi-selection falls back to the rename dialog.
- **Info/preview pane** — text/code/markdown/HTML source previews with line
  limits, PDF text extraction, DOCX/XLSX/PPTX/ODF/RTF text previews, media
  metadata (WAV/MP3/FLAC/MP4 duration, resolution, tags), image previews
  decoded to RGBA and uploaded to the window, archive listings, metadata and
  properties sections. Image previews expose Rotate/Flip/Set wallpaper and
  zoom controls (Fit, +/-); media previews expose Play, Pause/Resume, Stop,
  ±10s seek, a drag/keyboard position slider, elapsed/total time and a playlist
  of the current folder's media files (Prev/Next, click to play, auto-advance)
  via Windows MCI.
- **Dual pane** — vertical or horizontal split with an independent secondary tab.
- **Shelf pane** — collection of paths (Add to shelf from the context
  menu/palette; select rows, Copy/Cut/Remove/Clear, paste into the active
  folder; cut shelf items are removed from the shelf after a successful paste).
  Toggle it from the toolbar, `Ctrl+Shift+S` or the settings action; shelf
  items, selection and open state persist in the saved session.
- **Dialogs** — rename, new folder/file, delete/recycle confirmation, conflict
  resolution, compress, extract, bulk rename, shortcut, folder alias, key
  binding, Git clone/branch, properties, alternate data streams, permission
  entry/owner dialogs, image crop/resize dialogs, paginated settings
  (Appearance, Layout, Folders, Actions, About) with working toggles for theme,
  date format, size units, layout/sort/group, panes, toolbar/status bar,
  hidden/protected/extensions, delete/conflict policies, archive format and
  compression, search/thumbnail/smooth-scroll options, Home widgets and
  per-column visibility; the Folders page lists folder aliases with Remove
  buttons plus an Add alias button/`AddFolderAlias` action (name + path saved
  to settings and reflected in the sidebar/Quick Access); preview popup, error
  and command palette.
- **Status center** — operation history popup with running/completed/failed
  states, plus toast messages.
- **Keyboard shortcuts** — Ctrl+C/X/V, F2, Delete, F5, Ctrl+A, Ctrl+Shift+N,
  Ctrl+N (new window), Ctrl+T, Ctrl+W, Ctrl+Shift+P, Ctrl+Shift+S (shelf pane), Ctrl+L, Ctrl+,
  (settings), Ctrl+F, Ctrl+Z/Y,
  F11 (full screen), Escape, Up/Down
  (selection move), Shift+Up/Down (extend selection), Home/End/PageUp/PageDown,
  Enter (open focused item / submit path edit), Backspace (up), Alt+Up (up),
  etc.

The UI is a custom immediate-mode Blood UI drawing a WinUI-style layout; it is
not a XAML/WinUI 3 shell and does not embed Windows Explorer controls.

## CLI

Run `bloodfiles help` for the full list. Highlights:

| Area | Commands |
|---|---|
| Files | `ls`, `stat`, `mkdir`, `touch`, `rm`, `cp`, `mv`, `rename`, `bulk-rename`, `search` |
| Archives | `compress`, `extract`, `archive list/create/extract` (ZIP, TAR, GZip, 7z via Windows bsdtar) |
| Images | `image info`, `image rotate/flip/resize/crop/convert`, `image wallpaper`, `icon <path> [--size N] [--out png]` |
| Inspection | `hash`, `props`, `preview`, `security info/owner/add/remove/move`, `signature`, `shell-menu <path> [--list] [--json]`, `ads`, `tags` |
| Media | `media play <path> [--wait] [--start ms]`, `media stop` (Windows MCI playback) |
| Navigation | `home`, `drives`, `recycle list/info/empty/restore`, `wsl`, `network` |
| Shell | `open`, `explore`, `terminal`, `properties`, `copy-path`, `shortcut`, `drive format/eject` |
| Git | `git status/info/branches/log/checkout/init/clone/fetch/pull/push` |
| App | `settings show/get/set/path/reset`, `session show/path`, `actions list/search/show` |
| UI | `ui`, `gui`, `browse` (open the desktop window), `window [path]` (open a new window) |

Bulk rename tokens: `%name%`, `%ext%`, `%counter%`, `%n%`, `%date%`.

Settings, session and tags are stored under `%LOCALAPPDATA%\BloodFiles`
(`settings.json`, `session.json`, `tags.json`), falling back to
`~/.bloodfiles` when `LOCALAPPDATA` is unset.

## Architecture

Single Blood package `bloodfiles` (`package.blood`):

| Path | Namespace | Role |
|---|---|---|
| `files/types.blood` | `files` | Domain model: `FileItem`, tabs, groups, drives, sidebar, dialogs, properties, preview, Git, widgets, session |
| `files/path.blood`, `size.blood`, `date.blood` | `files` | Path normalization/join/crumbs, human-readable sizes, date formatting |
| `files/sort.blood`, `search.blood`, `selection.blood` | `files` | Sort/group/filter pipeline, recursive search/query matching, selection ranges |
| `files/fs.blood`, `win.blood` | `files` | High-level filesystem operations and FFI service bindings (`WinFs`, `WinShell`) |
| `files/archive.blood` | `files` | ZIP/TAR/GZip readers and writers, 7z via Windows bsdtar, safe entry paths, extraction |
| `files/image_edit.blood` | `files` | RGBA transforms (rotate/flip/crop/resize), PNG/BMP encoders, image file edits |
| `files/pdf.blood`, `office.blood`, `media.blood` | `files` | PDF text extraction, OOXML/ODF/RTF text extraction, WAV/MP3/FLAC/MP4 metadata |
| `files/hash.blood`, `properties.blood`, `preview.blood` | `files` | CRC32/MD5/SHA family, properties sections/hashes, text/image/archive/PDF/Office/media previews |
| `files/tags.blood`, `settings.blood`, `session.blood` | `files` | Tag store, settings persistence, `AppState` tabs/history/session/load/refresh |
| `files/operations.blood` | `files` | Status center, copy/move/delete/rename/bulk rename/extract/compress/undo entries |
| `files/actions.blood`, `commands.blood`, `dialogs.blood`, `navigation.blood`, `git.blood`, `widgets.blood` | `files` | Action registry + palette/keybindings, command dispatch, dialog models, history, git CLI integration, home widgets |
| `bloodfiles/app.blood` | `bloodfiles.app` | CLI entry point (`main`) and all subcommands |
| `bloodfiles/ui.blood` | `bloodfiles.ui` | Desktop window, messages, drawing, uploads, dialogs, palette |
| `bloodfiles/ui_tests.blood` | `bloodfiles.ui` | Headless draw/input/message tests |
| `native/win_common.h`, `win_fs.c`, `win_shell.c` | C23 | Win32/COM shims exposed as `files.WinFs` / `files.WinShell` |

`package.blood` wires the FFI symbols (`bloodfiles_*`), C sources, libraries and
the Windows icon/version metadata. `blood-lint.json` records the intentional
lint allowances.

## Build and installer

```powershell
# From a shell with Blood/LLVM on PATH (Git Bash: source ~/.capy/work/blood-env.sh)
scripts\build-windows.cmd
# or explicitly:
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build-windows.ps1
```

Outputs:

| Path | Purpose |
|---|---|
| `build\bloodfiles.exe` | Console-subsystem CLI + UI |
| `build\BloodFiles Desktop.exe` | Windows GUI-subsystem copy (no console window) |
| `dist\BloodFiles-0.1.0-win64.zip` | Portable archive |
| `dist\BloodFiles-Setup-0.1.0.exe` | Inno Setup 6 installer |

The script runs `blood check`, `blood lint`, `blood test`, builds the release
binary, patches the GUI copy's PE subsystem, creates the portable zip and
invokes Inno Setup 6 (`ISCC.exe`) when available. Flags: `-SkipTests`,
`-SkipLint`, `-SkipInstaller`, `-SkipPortable`, `-Version`, `-Blood`, `-Iscc`.
The icon is regenerated with `python scripts/make_icon.py`.

## Scope, approximations and unsupported features

Implemented in Blood with Windows-native shims:

- Directory listing, metadata, attributes, timestamps, long paths, hard links
  and symlinks; copy/move/rename/delete with conflict policies; Recycle Bin
  trash/list/restore/empty; shell shortcuts (`.lnk`), ADS streams, file icons.
- ZIP (deflate/store), TAR, GZip and 7z compression/extraction with path
  traversal protection. 7z uses the Windows-bundled bsdtar
  (`C:\Windows\System32\tar.exe`, libarchive + LZMA); listing, creation,
  extraction and preview work, with archive sizes parsed from `tar -tvf`.
- Text/code/markdown/HTML source previews, image metadata and decoded RGBA
  previews (PNG/JPEG/GIF/BMP/WebP via `pkg/image`), archive listings.
- PDF text extraction (uncompressed and FlateDecode streams, literal/hex
  strings, UTF-16BE, page count; encrypted PDFs report that extraction is not
  available), OOXML (`.docx`/`.xlsx`/`.pptx`) and OpenDocument
  (`.odt`/`.ods`/`.odp`) text extraction from ZIP+XML, and RTF text stripping.
- Media metadata parsing for WAV (PCM/float, duration, channels, bitrate),
  MP3 (ID3v2 tags + MPEG frame header), FLAC (STREAMINFO + Vorbis comments)
  and MP4/M4A/MOV (`mvhd` duration, `tkhd` resolution). Media playback uses
  Windows MCI (`winmm`) for WAV/MP3/MP4/M4A/WMA/AVI/MOV/MIDI, with preview-pane
  Play, Pause/Resume, Stop, ±10s seek and elapsed/total time, plus
  `media play [--wait] [--start ms]` / `media stop` CLI commands.
- Image editing in Blood: rotate left/right/180, flip horizontal/vertical,
  crop, nearest/bilinear resize, PNG/BMP encoding, in-place rotation for
  PNG/BMP and sibling `_rotated.png`/`_flipped.png` output for other formats;
  `RotateLeft`/`RotateRight`/`FlipHorizontal`/`FlipVertical`/`CropImage`/
  `ResizeImage` actions (including crop/resize dialogs prefilled from the image
  dimensions) and `SetAsWallpaperBackground` via `SystemParametersInfoW`.
- Cloud sync status inferred from Windows placeholder attributes and
  OneDrive/SharePoint paths (`Online-only`, `Always available`,
  `Available on demand`, `Offline`, `Available locally`), used by the sync
  status sort/group, properties and Details view.
- Native shell icons in Details/Cards views (extracted through
  `PrivateExtractIconsW`/`SHGetFileInfoW`, uploaded to the UI image cache with
  kind-dot fallback), and selection preservation by path across refresh.
- Properties pages (general, drive, hashes, security owner/group/ACE entries
  for files and folders, signature status/signer/issuer/message, ADS), with an
  in-app Security section in the Properties dialog that lists entries, moves
  entries up/down, removes entries by raw ACL index, adds Allow/Deny entries
  with a rights level (Read, Read & execute, Modify, Full control) and
  inheritance mode (This folder only, Subfolders and files, Subfolders only,
  Files only), and changes the owner. The security helpers accept SID strings
  or account names (`Users`, `BUILTIN\Users`, `DOMAIN\user`); `security add`
  accepts `--rights` and `--inherit` flags and `security move <path> <index>
  up|down` reorders explicit entries. Git status/info/branches/log/checkout/
  init/clone/fetch/pull/push via the installed `git` CLI.
- Drives/volumes, known folders, WSL distro registry, network locations
  (`WNet`), shell execute/open/explore/terminal/Properties, clipboard file
  lists, format/eject dialogs, shortcut creation, and `security owner/add/remove/move`
  CLI ACL helpers.

Known approximations and unsupported features:

- **PDF previews** extract text only; there is no page rasterizer/WebView
  rendering, so scanned/image-only PDFs show no text. **Media previews** show
  parsed metadata and expose MCI Play, Pause/Resume, Stop, ±10s seek, a
  drag/keyboard position slider and a folder playlist with Prev/Next and
  auto-advance; playback format support depends on installed Windows MCI
  codecs, and there is no volume control or FLAC playback fallback (FLAC still
  opens in the system player). Legacy binary Office formats (`.doc`/`.xls`/`.ppt`) are not parsed.
  OOXML/ODF extraction is text-only (no layout, images, charts or formatting).
- **Image editing** supports PNG and BMP output; JPEG/GIF/WebP/TIFF/QOI/TGA
  inputs are decoded and edited, but actions save a sibling PNG copy instead of
  rewriting the original format. The UI exposes rotate/flip/crop/resize/
  wallpaper buttons, with crop and resize dialogs writing sibling PNG files.
- **Share, Start menu pinning, lock-screen/slideshow backgrounds, shell
  extension/context-menu integration and real cloud provider sync APIs** are
  not implemented; sync status is attribute/path-based. `open_properties`
  launches the Windows shell properties dialog rather than an in-app editor.
- **Security** exposes owner, group and ACE read plus owner set/add/remove/move
  ACE helpers through the CLI/FFI, and the Properties dialog offers an ACL
  editor (list/reorder/remove entries, add Allow/Deny entries with Read,
  Read & execute, Modify or Full control rights and folder/subfolder/file
  inheritance modes, change owner; Windows only stores inheritance flags on
  folders, so on files the entry applies to the file itself). Advanced ACL
  editing (individual fine-grained permission bits, audit/mandatory-label
  entries and multi-ACE replacement) is not implemented.
- **UI coverage**: the desktop shell wires navigation, keyboard selection,
  path editing, live folder refresh, layout/sort/group, search, preview/info
  (including zoom), dialogs (including alternate data streams), palette, status
  center, action bar, context menu, image buttons, session restore and theme
  paths; many of the 100+ registry actions are available from the command
  palette/CLI but do not each have a dedicated toolbar control. Actions for
  closing tabs to the left/right, pasting items as shortcuts and cycling
  settings (theme, date format, size units, layout/sort/group, delete and
  conflict policies, archive format/compression, hidden/protected files,
  thumbnails, smooth scrolling, natural-language search, folder sizes, widgets,
  toolbar/status bar, shelf pane and column visibility) are implemented in the
  shared command dispatcher and surfaced in the settings dialog pages; they
  are also listed in the action registry for command-palette search. The shelf
  pane, security ACL editor, inline rename and crop/resize image dialogs
  are rendered and interactive in the desktop UI.
- **Drag and drop** — rows in ungrouped Details/List views can be dragged onto
  a folder row to move items into it. Dropping files or folders from Explorer
  onto the BloodFiles window copies them into the active folder (or opens a
  dropped folder when Home or another special view is active; dropping a
  folder into itself is rejected). Dragging to sidebar entries/tabs, drag
  between windows and dragging out to other apps are not implemented.
  **Huge-folder views** use incremental `Load more` paging (400 items per step)
  instead of true row virtualization, so very large folders still build rows
  for the currently loaded slice.
- **Native Windows shell context menu**: the `Windows menu` context action
  (`ShowShellContextMenu`) and `shell-menu <path>` invoke the real Windows
  shell context menu (standard verbs such as Open, Open with, Cut/Copy/Paste,
  Create shortcut, Delete, Rename, Properties and their submenus; `--list`/
  `--json` print the available entries). It queries standard verbs
  (`CMF_DEFAULTONLY`) rather than every third-party extension, and the app
  still has its own right-click menu for BloodFiles actions.
- **Tests** run against Blood's in-memory `MemFs` for the core/UI suites and a
  native link check for the C shims; Windows-specific behavior (drives, ACLs,
  signatures, Recycle Bin, icons, WSL, network, 7z via bsdtar, wallpaper) is
  exercised by CLI smoke runs on Windows rather than in the cross-platform test
  suite.
