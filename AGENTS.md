# BloodFiles

A port of files-community/Files (Windows Files app, reference commit
`7bf22234d`) to Blood 0.0.26, with native Win32/COM shims.

- Build/test environment (Windows): source `~/.capy/work/blood-env.sh` to get
  `blood`, `clang.exe`/`lld-link.exe` (LLVM 21.1.8) and `BLOOD_CC` on PATH.
- Inner loop: `blood check`, `blood lint`, `blood test` (or
  `blood test 'bloodfiles.ui.ui selection, dialogs, palette and tabs on MemFs'`).
- Binary: `blood build bloodfiles.app.main -o build/bloodfiles.exe`.
- Windows release: `scripts\build-windows.cmd` (or
  `powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build-windows.ps1`)
  runs check/lint/test, builds `build\bloodfiles.exe` (console) and
  `build\BloodFiles Desktop.exe` (GUI subsystem), `dist\BloodFiles-<ver>-win64.zip` and
  the Inno Setup installer `dist\BloodFiles-Setup-<ver>.exe` (Inno Setup 6 at
  `C:\Program Files (x86)\Inno Setup 6\ISCC.exe`).
- Icon: `python scripts/make_icon.py` regenerates `assets/bloodfiles.ico`/`.png`;
  `package.blood` `windows: Windows { ... }` embeds icon + `VERSIONINFO`.
- Language rules: `blood guide language`, `blood guide packages`, `blood guide ui`,
  `blood guide std`; package signatures: `blood map --sig '<pkg>.*'`.
- Reference C#/WinUI sources live in `Q:\Files`; the reference Blood port
  layout/patterns are in `Q:\BloodOBS`. Treat both as read-only.
- Keep modules small and namespaced after the Files counterparts:
  core `files/*.blood` (namespace `files`), CLI `bloodfiles/app.blood`
  (`bloodfiles.app`), desktop UI `bloodfiles/ui.blood` (`bloodfiles.ui`).
- Module map (each file has a header comment): `types`, `path`, `size`, `date`,
  `sort`, `search`, `selection`, `fs`, `win`, `archive`, `image_edit`, `pdf`,
  `office`, `media`, `hash`, `properties`, `preview`, `tags`, `settings`,
  `session`, `operations`, `actions`, `commands`, `dialogs`, `navigation`,
  `git`, `widgets`; native `win_common.h`, `win_fs.c`, `win_shell.c`; tests
  `files/files_tests.blood`, `files/modules_tests.blood`,
  `bloodfiles/ui_tests.blood`.
- Native code: `files.WinFs` and `files.WinShell` are `shareable extern
  service`s declared in `files/win.blood`. Functions calling them declare
  `needs { WinFs, WinShell }` (plus `std.sys.Fs`/`Env`/`Clock`/`Process` as
  needed); `main` and tests `provide { files.WinFs, files.WinShell }` (tests
  also provide `std.sys.MemFs`, `Env.Empty`, `Clock.Fixed`, `Process.Test`).
  The UI draws only from `UiState`; service calls happen in message handlers
  (`on_ui_core`) and `run_ui`'s upload step.
- `bloodfiles/ui.blood`: `Msg` is the message enum, `UiState` holds
  `files.AppState`, settings, tags and preview image state, `draw_ui` renders
  the shell, `on_ui_core` applies transitions. Keep draw functions pure except
  `std.sys.Clock` for date formatting; new service use goes in update.
- `blood-lint.json` lists lint rules intentionally relaxed for this codebase
  (clone-heavy functional style, defensive catches, manual loops) and affine
  types (`files.FileItem`, `files.SortSpec`, `files.Settings`,
  `files.ActionContext`).
- `README.md` is the user-facing documentation; keep the unsupported-features
  section honest when behavior changes.
