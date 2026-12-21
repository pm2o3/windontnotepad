# WinDontNotepad (Notepad Classic)

A faithful, pure plain-text Windows 10 Notepad replacement and reversible Windows 11 hook installer/restorer.

Built for users who find Windows 11's Store Notepad frustrating — **no rich text, no Markdown formatting, no embedded images, no tabs, no mystery auto-reopened sessions, and no AI menus.** Pasting from browsers, Word, PDFs, or email always produces clean, predictable plain text.

## Downloads

Grab the latest CI-built binaries from [**Releases**](https://github.com/pm2o3/windontnotepad/releases):

- **`NotepadClassicSetup.exe`** (~596 KB) — Single-file GUI & CLI installer and 1-click Windows 11 restorer (embeds `NotepadClassic.exe` inside). Copy this one file to any Windows 11 PC to install or revert.
- **`NotepadClassic.exe`** (~360 KB) — Standalone portable plain-text editor. Runs directly anywhere with zero installation and zero admin privileges.

Both executables are statically linked (`/MT`) against inbox Windows DLLs only — no .NET, VC++ Redistributable, WebView2, or Electron runtime required.

---

## How to Verify This Isn't Malicious

This repository is intentionally small, readable, and built publicly in GitHub Actions so anyone can audit every line before running an `.exe`:

1. **Read the entire source code** (~4,800 lines of plain C++20/Win32):
   - **Editor** (`src/editor/`): Pure Win32 `EDIT` control ([`main.cpp`](src/editor/main.cpp), [`edit_ops.cpp`](src/editor/edit_ops.cpp), [`encoding.cpp`](src/editor/encoding.cpp), [`file_io.cpp`](src/editor/file_io.cpp), [`find_replace.cpp`](src/editor/find_replace.cpp), [`print.cpp`](src/editor/print.cpp), [`settings.cpp`](src/editor/settings.cpp)).
   - **Windows 11 hook installer & restorer** (`src/setup/`): Every single registry key, file path, and PowerShell command is in one file: [`src/setup/hooks.cpp`](src/setup/hooks.cpp) (GUI/CLI wrapper in [`src/setup/setup_main.cpp`](src/setup/setup_main.cpp)).
   - **Icon generator**: [`assets/generate_icon.py`](assets/generate_icon.py) generates `assets/notepad_classic.ico` procedurally using only Python's standard library.
2. **Zero networking code**: Neither `NotepadClassic.exe` nor `NotepadClassicSetup.exe` imports any networking DLL (`ws2_32.dll`, `winhttp.dll`, `wininet.dll`), enforced automatically in CI (`.github/workflows/build.yml`).
   - `NotepadClassic.exe` only imports `USER32`, `GDI32`, `COMDLG32`, `COMCTL32`, `SHELL32`, `ole32`, `ADVAPI32`, `KERNEL32`, and `WINSPOOL.DRV` (printing).
   - `NotepadClassicSetup.exe` only imports `USER32`, `GDI32`, `COMCTL32`, `SHELL32`, `ole32`, `ADVAPI32`, `KERNEL32`.
3. **Verify Release `.exe`s match this exact public source**:
   - Releases are built directly by GitHub Actions (`.github/workflows/build.yml`) with `SHA256SUMS.txt` and GitHub Build Provenance Attestations:
     ```powershell
     Get-FileHash .\NotepadClassicSetup.exe -Algorithm SHA256
     gh attestation verify .\NotepadClassicSetup.exe --owner pm2o3
     ```
   - Or compile your own `.exe`s locally in one command (`.\build.ps1`).
4. **Exact system changes made by `NotepadClassicSetup.exe`** (all backed up to `C:\ProgramData\NotepadClassic\hook_backup.ini` and reverted by **Restore Win 11 Notepad**):
   - Copies binaries to `C:\Program Files\NotepadClassic\`
   - Sets IFEO `Debugger` on `HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\notepad.exe\{0,1,2}` (`System32`, `SysWOW64`, `Windows`)
   - Registers `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\notepad.exe`
   - Registers `NotepadClassic.TextFile`, `Applications\NotepadClassic.exe`, Default Apps capabilities, `txtfilelegacy`, and `.txt\ShellNew` (**Right-Click → New → Text Document**)
   - Optionally adds `HKLM\SOFTWARE\Classes\*\shell\NotepadClassicEdit` (**Edit in Notepad**) and Start Menu shortcut `%ProgramData%\Microsoft\Windows\Start Menu\Programs\Notepad.lnk`
   - Optionally removes per-user `Microsoft.WindowsNotepad` via `Remove-AppxPackage` (reversible offline via `Add-AppxPackage -Register` or Microsoft Store on Restore)
   - Registers uninstaller under `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\NotepadClassic`

---

## Classic Windows 10 Features

- **100% Plain-Text Editing & Pasting**: Pure Win32 `EDIT` control (30 KB limit removed) with explicit `CF_UNICODETEXT` / `CF_TEXT` paste handling and automatic `CRLF`/`LF`/`CR` normalization on paste.
- **Zero-Nag Single-Window Design**: No tabs, no auto-reopened mystery tabs, no Markdown rendering, no "New Notepad is available" banner.
- **Full Encoding & Line-Ending Support**: UTF-8 (default), UTF-8 with BOM, UTF-16 LE, UTF-16 BE, and ANSI; preserves `Windows (CRLF)`, `Unix (LF)`, and `Macintosh (CR)` line endings; Open and Save As dialogs include an Encoding selector.
- **Familiar Menus & Shortcuts**:
  - `File`: New (`Ctrl+N`), New Window (`Ctrl+Shift+N`), Open (`Ctrl+O`), Save (`Ctrl+S`), Save As (`Ctrl+Shift+S`), Page Setup (`&f`, `&p`, `&d`, `&t`, `&l`, `&c`, `&r` headers/footers), Print (`Ctrl+P`), Exit
  - `Edit`: Undo (`Ctrl+Z`), Cut/Copy/Paste/Delete, `Ctrl+Backspace` word delete, Find (`Ctrl+F`), Find Next (`F3`), Find Previous (`Shift+F3`), Replace (`Ctrl+H`), Go To (`Ctrl+G`), Select All (`Ctrl+A`), Time/Date (`F5`)
  - `Format`: Word Wrap, Font picker (defaults to `Consolas` 11 pt)
  - `View`: Zoom In (`Ctrl++` / `Ctrl+Wheel`), Zoom Out (`Ctrl+-`), Restore Zoom (`Ctrl+0`), 5-pane Status Bar (`Ln/Col`, Zoom %, Line Endings, Encoding)
- **Classic Quirks Preserved**: `.LOG` automatic diary timestamping, `*` modified marker in the title bar, drag-and-drop file opening, classic `Save / Don't Save / Cancel` close prompt, and full CLI compatibility (`/A`, `/W`, `/P`, `/PT`, unquoted paths with spaces, and `--ifeo`).
- **High-DPI Crisp**: `PerMonitorV2` DPI aware.

---

## Installing & Reverting on Windows 11

### GUI (Recommended)

Double-click **`NotepadClassicSetup.exe`**:

- Click **Install Classic Notepad** to replace Windows 11 Notepad across Start Menu, `.txt` files, `Win+R -> notepad`, context menu, and legacy `notepad.exe` calls (uncheck *"Remove Windows 11 Store Notepad"* to run side-by-side instead).
- Click **Restore Win 11 Notepad** at any time (or uninstall from **Windows Settings → Installed Apps**) to undo every registry change and restore Windows 11's Store Notepad.

### CLI Options

```powershell
# Inspect current Windows hook status (no admin required)
.\NotepadClassicSetup.exe --status

# Full seamless takeover (prompts for UAC if not elevated)
.\NotepadClassicSetup.exe --install

# Coexist mode (keep Windows 11 Store Notepad installed)
.\NotepadClassicSetup.exe --install --keep-store-notepad

# Unattended install / restore
.\NotepadClassicSetup.exe --install --quiet
.\NotepadClassicSetup.exe --restore --quiet
```

---

## Building from Source

Requires Visual Studio with the MSVC C++ x64 build tools and Windows 10/11 SDK (and Python 3 if regenerating the icon):

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

Run the automated test suite:

```powershell
.\build\unit_tests.exe
```

## License

[MIT](LICENSE)
