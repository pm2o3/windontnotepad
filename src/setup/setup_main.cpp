#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>

#include "hooks.h"
#include "setup_resource.h"
#include "../common/version.h"

#include <cstdio>
#include <cwctype>
#include <string>
#include <vector>

namespace nc {

namespace {

enum class SetupAction {
    GuiIdle = 0,
    CliStatus,
    CliInstall,
    CliUninstall,
    GuiAutoInstall,
    GuiAutoRestore,
};

struct SetupCli {
    SetupAction action = SetupAction::GuiIdle;
    InstallOptions opts;
    bool quiet = false;
};

bool EqI(const wchar_t* a, const wchar_t* b) {
    return _wcsicmp(a, b) == 0;
}

SetupCli ParseSetupCli() {
    SetupCli cli;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return cli;

    for (int i = 1; i < argc; ++i) {
        if (EqI(argv[i], L"--status")) {
            cli.action = SetupAction::CliStatus;
        } else if (EqI(argv[i], L"--install")) {
            cli.action = SetupAction::CliInstall;
        } else if (EqI(argv[i], L"--uninstall") || EqI(argv[i], L"--restore")) {
            cli.action = SetupAction::CliUninstall;
        } else if (EqI(argv[i], L"--gui-install")) {
            cli.action = SetupAction::GuiAutoInstall;
        } else if (EqI(argv[i], L"--gui-restore")) {
            cli.action = SetupAction::GuiAutoRestore;
        } else if (EqI(argv[i], L"--keep-store-notepad")) {
            cli.opts.removeStoreNotepad = false;
        } else if (EqI(argv[i], L"--no-context-menu")) {
            cli.opts.addContextMenu = false;
        } else if (EqI(argv[i], L"--no-start-menu")) {
            cli.opts.createStartMenuShortcut = false;
        } else if (EqI(argv[i], L"--quiet") || EqI(argv[i], L"/S")) {
            cli.quiet = true;
        }
    }
    LocalFree(argv);
    return cli;
}

std::wstring BuildInstallFlagString(const InstallOptions& opts) {
    std::wstring flags;
    if (!opts.removeStoreNotepad) flags += L" --keep-store-notepad";
    if (!opts.addContextMenu) flags += L" --no-context-menu";
    if (!opts.createStartMenuShortcut) flags += L" --no-start-menu";
    return flags;
}

bool RelaunchElevated(const std::wstring& params, bool waitForExit, DWORD* outExitCode = nullptr) {
    wchar_t selfPath[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, selfPath, MAX_PATH) == 0) {
        return false;
    }

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = waitForExit ? SEE_MASK_NOCLOSEPROCESS : 0;
    sei.lpVerb = L"runas";
    sei.lpFile = selfPath;
    sei.lpParameters = params.c_str();
    sei.nShow = SW_SHOWNORMAL;

    if (!ShellExecuteExW(&sei)) {
        return false;
    }

    if (waitForExit && sei.hProcess) {
        WaitForSingleObject(sei.hProcess, INFINITE);
        if (outExitCode) {
            GetExitCodeProcess(sei.hProcess, outExitCode);
        }
        CloseHandle(sei.hProcess);
    }
    return true;
}

void PrintToParentConsole(const std::wstring& text) {
    bool attached = (AttachConsole(ATTACH_PARENT_PROCESS) != 0);
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut && hOut != INVALID_HANDLE_VALUE) {
        std::wstring withNl = text + L"\r\n";
        DWORD written = 0;
        if (!WriteConsoleW(hOut, withNl.c_str(), static_cast<DWORD>(withNl.size()), &written, nullptr)) {
            // Redirected stdout (pipe / file): write UTF-8
            int needed = WideCharToMultiByte(CP_UTF8, 0, withNl.c_str(), static_cast<int>(withNl.size()), nullptr, 0, nullptr, nullptr);
            if (needed > 0) {
                std::string utf8(static_cast<size_t>(needed), '\0');
                WideCharToMultiByte(CP_UTF8, 0, withNl.c_str(), static_cast<int>(withNl.size()), utf8.data(), needed, nullptr, nullptr);
                WriteFile(hOut, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
            }
        }
    }
    if (attached) {
        FreeConsole();
    }
}

struct DialogState {
    SetupCli initialCli;
    HFONT hTitleFont = nullptr;
};

void RefreshDialogStatus(HWND hDlg) {
    SystemHookStatus st = InspectSystemStatus();
    SetDlgItemTextW(hDlg, IDC_STATUS_TEXT, FormatStatusSummary(st).c_str());

    bool elevated = st.isAdmin;
    SendDlgItemMessageW(hDlg, IDC_BTN_INSTALL, BCM_SETSHIELD, 0, elevated ? FALSE : TRUE);
    SendDlgItemMessageW(hDlg, IDC_BTN_RESTORE, BCM_SETSHIELD, 0, elevated ? FALSE : TRUE);
}

InstallOptions ReadOptionsFromDialog(HWND hDlg) {
    InstallOptions opts;
    opts.removeStoreNotepad = (IsDlgButtonChecked(hDlg, IDC_OPT_REMOVE_STORE) == BST_CHECKED);
    opts.addContextMenu = (IsDlgButtonChecked(hDlg, IDC_OPT_CONTEXT_MENU) == BST_CHECKED);
    opts.createStartMenuShortcut = (IsDlgButtonChecked(hDlg, IDC_OPT_START_MENU) == BST_CHECKED);
    return opts;
}

void RunGuiInstall(HWND hDlg, const InstallOptions& opts) {
    if (!IsProcessElevated()) {
        std::wstring params = L"--gui-install" + BuildInstallFlagString(opts);
        if (RelaunchElevated(params, false)) {
            EndDialog(hDlg, IDOK);
        }
        return;
    }

    EnableWindow(GetDlgItem(hDlg, IDC_BTN_INSTALL), FALSE);
    EnableWindow(GetDlgItem(hDlg, IDC_BTN_RESTORE), FALSE);
    SetDlgItemTextW(hDlg, IDC_LOG_EDIT, L"Installing Notepad Classic and configuring Windows 11 hooks...\r\n");
    UpdateWindow(hDlg);

    std::wstring log;
    bool ok = InstallNotepadClassic(opts, log);
    SetDlgItemTextW(hDlg, IDC_LOG_EDIT, log.c_str());
    RefreshDialogStatus(hDlg);

    EnableWindow(GetDlgItem(hDlg, IDC_BTN_INSTALL), TRUE);
    EnableWindow(GetDlgItem(hDlg, IDC_BTN_RESTORE), TRUE);

    MessageBoxW(
        hDlg,
        ok ? L"Notepad Classic has been installed and hooked into Windows 11."
           : L"Installation encountered an error. See the log for details.",
        L"Notepad Classic Setup",
        MB_OK | (ok ? MB_ICONINFORMATION : MB_ICONERROR));
}

void RunGuiRestore(HWND hDlg) {
    if (!IsProcessElevated()) {
        if (RelaunchElevated(L"--gui-restore", false)) {
            EndDialog(hDlg, IDOK);
        }
        return;
    }

    EnableWindow(GetDlgItem(hDlg, IDC_BTN_INSTALL), FALSE);
    EnableWindow(GetDlgItem(hDlg, IDC_BTN_RESTORE), FALSE);
    SetDlgItemTextW(hDlg, IDC_LOG_EDIT, L"Uninstalling Notepad Classic and restoring Windows 11 Notepad...\r\n");
    UpdateWindow(hDlg);

    std::wstring log;
    bool needsStore = false;
    bool ok = UninstallAndRestoreWin11(log, needsStore);
    SetDlgItemTextW(hDlg, IDC_LOG_EDIT, log.c_str());
    RefreshDialogStatus(hDlg);

    EnableWindow(GetDlgItem(hDlg, IDC_BTN_INSTALL), TRUE);
    EnableWindow(GetDlgItem(hDlg, IDC_BTN_RESTORE), TRUE);

    if (ok && needsStore) {
        int res = MessageBoxW(
            hDlg,
            L"Notepad Classic was uninstalled and Windows hooks were restored.\n\nWindows 11 Notepad was not cached locally. Open Microsoft Store to reinstall Windows Notepad now?",
            L"Notepad Classic Setup",
            MB_YESNO | MB_ICONINFORMATION);
        if (res == IDYES) {
            ShellExecuteW(hDlg, L"open", L"ms-windows-store://pdp/?productid=9MSMLRH6LZF3", nullptr, nullptr, SW_SHOWNORMAL);
        }
    } else {
        MessageBoxW(
            hDlg,
            ok ? L"Windows 11 Notepad defaults have been restored."
               : L"Restore encountered an error. See the log for details.",
            L"Notepad Classic Setup",
            MB_OK | (ok ? MB_ICONINFORMATION : MB_ICONERROR));
    }
}

void LaunchTestEditor(HWND hDlg) {
    SystemHookStatus st = InspectSystemStatus();
    if (st.classicFilesInstalled) {
        ShellExecuteW(hDlg, L"open", st.installedExePath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }

    // Try sibling NotepadClassic.exe next to Setup
    wchar_t selfPath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
    std::wstring dir = selfPath;
    size_t slash = dir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        std::wstring sibling = dir.substr(0, slash + 1) + NC_EDITOR_EXE_NAME;
        if (GetFileAttributesW(sibling.c_str()) != INVALID_FILE_ATTRIBUTES) {
            ShellExecuteW(hDlg, L"open", sibling.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }
    }

    MessageBoxW(hDlg, L"Click 'Install Classic Notepad' first to install NotepadClassic.exe.", L"Notepad Classic Setup", MB_OK | MB_ICONINFORMATION);
}

INT_PTR CALLBACK SetupDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));

    switch (msg) {
    case WM_INITDIALOG: {
        state = reinterpret_cast<DialogState*>(lParam);
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));

        HICON hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_SETUP_ICON));
        SendMessageW(hDlg, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hIcon));
        SendMessageW(hDlg, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hIcon));

        // Bold title font
        HFONT hBaseFont = reinterpret_cast<HFONT>(SendDlgItemMessageW(hDlg, IDC_SETUP_TITLE, WM_GETFONT, 0, 0));
        if (hBaseFont) {
            LOGFONTW lf{};
            GetObjectW(hBaseFont, sizeof(lf), &lf);
            lf.lfWeight = FW_SEMIBOLD;
            lf.lfHeight = MulDiv(lf.lfHeight, 13, 10);
            state->hTitleFont = CreateFontIndirectW(&lf);
            if (state->hTitleFont) {
                SendDlgItemMessageW(hDlg, IDC_SETUP_TITLE, WM_SETFONT, reinterpret_cast<WPARAM>(state->hTitleFont), TRUE);
            }
        }

        CheckDlgButton(hDlg, IDC_OPT_REMOVE_STORE, state->initialCli.opts.removeStoreNotepad ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hDlg, IDC_OPT_CONTEXT_MENU, state->initialCli.opts.addContextMenu ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hDlg, IDC_OPT_START_MENU, state->initialCli.opts.createStartMenuShortcut ? BST_CHECKED : BST_UNCHECKED);

        SetDlgItemTextW(hDlg, IDC_LOG_EDIT, L"Ready. Click 'Install Classic Notepad' to replace Windows 11 Notepad, or 'Restore Win 11 Notepad' to revert everything cleanly.");
        RefreshDialogStatus(hDlg);

        if (state->initialCli.action == SetupAction::GuiAutoInstall) {
            PostMessageW(hDlg, WM_COMMAND, MAKEWPARAM(IDC_BTN_INSTALL, BN_CLICKED), 0);
        } else if (state->initialCli.action == SetupAction::GuiAutoRestore) {
            PostMessageW(hDlg, WM_COMMAND, MAKEWPARAM(IDC_BTN_RESTORE, BN_CLICKED), 0);
        }
        return TRUE;
    }

    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDC_BTN_INSTALL:
            RunGuiInstall(hDlg, ReadOptionsFromDialog(hDlg));
            return TRUE;

        case IDC_BTN_RESTORE:
            RunGuiRestore(hDlg);
            return TRUE;

        case IDC_BTN_LAUNCH_EDITOR:
            LaunchTestEditor(hDlg);
            return TRUE;

        case IDC_BTN_CLOSE:
        case IDCANCEL:
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
        break;

    case WM_DESTROY:
        if (state && state->hTitleFont) {
            DeleteObject(state->hTitleFont);
            state->hTitleFont = nullptr;
        }
        return TRUE;
    }
    return FALSE;
}

} // namespace

} // namespace nc

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE /*hPrev*/, LPWSTR /*lpCmdLine*/, int /*nCmdShow*/) {
    using namespace nc;

    HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    SetupCli cli = ParseSetupCli();

    if (cli.action == SetupAction::CliStatus) {
        SystemHookStatus st = InspectSystemStatus();
        std::wstring summary = L"Notepad Classic Setup v" + std::wstring(NC_VERSION_STRING_W) + L"\r\n"
            + FormatStatusSummary(st) + L"\r\n"
            + L"Install Dir: " + st.installDir + L"\r\n"
            + L"Backup Present: " + (st.backupPresent ? L"Yes" : L"No");
        if (!st.storePackageFullName.empty()) {
            summary += L"\r\nStore Package: " + st.storePackageFullName;
        }
        PrintToParentConsole(summary);
        if (SUCCEEDED(hrCom)) CoUninitialize();
        return 0;
    }

    if (cli.action == SetupAction::CliInstall) {
        if (!IsProcessElevated()) {
            std::wstring params = L"--install" + BuildInstallFlagString(cli.opts) + (cli.quiet ? L" --quiet" : L"");
            DWORD code = 1;
            if (RelaunchElevated(params, true, &code)) {
                if (SUCCEEDED(hrCom)) CoUninitialize();
                return static_cast<int>(code);
            }
            if (SUCCEEDED(hrCom)) CoUninitialize();
            return 1;
        }
        std::wstring log;
        bool ok = InstallNotepadClassic(cli.opts, log);
        PrintToParentConsole(log);
        if (!cli.quiet) {
            MessageBoxW(nullptr, log.c_str(), L"Notepad Classic Setup", MB_OK | (ok ? MB_ICONINFORMATION : MB_ICONERROR));
        }
        if (SUCCEEDED(hrCom)) CoUninitialize();
        return ok ? 0 : 1;
    }

    if (cli.action == SetupAction::CliUninstall) {
        if (!IsProcessElevated()) {
            std::wstring params = L"--uninstall";
            if (cli.quiet) params += L" --quiet";
            DWORD code = 1;
            if (RelaunchElevated(params, true, &code)) {
                if (SUCCEEDED(hrCom)) CoUninitialize();
                return static_cast<int>(code);
            }
            if (SUCCEEDED(hrCom)) CoUninitialize();
            return 1;
        }
        std::wstring log;
        bool needsStore = false;
        bool ok = UninstallAndRestoreWin11(log, needsStore);
        PrintToParentConsole(log);
        if (!cli.quiet) {
            MessageBoxW(nullptr, log.c_str(), L"Notepad Classic Setup", MB_OK | (ok ? MB_ICONINFORMATION : MB_ICONERROR));
        }
        if (SUCCEEDED(hrCom)) CoUninitialize();
        return ok ? 0 : 1;
    }

    DialogState state;
    state.initialCli = cli;
    DialogBoxParamW(hInstance, MAKEINTRESOURCEW(IDD_SETUP_MAIN), nullptr, SetupDlgProc, reinterpret_cast<LPARAM>(&state));

    if (SUCCEEDED(hrCom)) {
        CoUninitialize();
    }
    return 0;
}
