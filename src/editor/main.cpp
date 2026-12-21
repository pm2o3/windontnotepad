#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>

#include "../common/cmdline.h"
#include "../common/version.h"
#include "app.h"
#include "edit_ops.h"
#include "file_io.h"
#include "find_replace.h"
#include "print.h"
#include "resource.h"
#include "settings.h"

#include <algorithm>
#include <string>

namespace nc {

namespace {

constexpr wchar_t kWindowClassName[] = L"NotepadClassicWindow";
AppState g_app;

UINT GetWindowDpiSafe(HWND hWnd) {
    UINT dpi = GetDpiForWindow(hWnd);
    return dpi > 0 ? dpi : 96;
}

int ScalePx(int px96, UINT dpi) {
    return MulDiv(px96, static_cast<int>(dpi), 96);
}

void UpdateStatusBarParts(AppState& app) {
    if (!app.hStatus || !IsWindow(app.hStatus)) return;
    RECT rc{};
    GetClientRect(app.hMainWnd, &rc);
    int w = rc.right - rc.left;

    // Classic Win10 Notepad 5-pane status bar:
    // [spacer] | [Ln X, Col Y] | [100%] | [Windows (CRLF)] | [UTF-8]
    int wEncoding = ScalePx(118, app.dpi);
    int wEol      = ScalePx(120, app.dpi);
    int wZoom     = ScalePx(52, app.dpi);
    int wPos      = ScalePx(136, app.dpi);

    int parts[5]{};
    parts[4] = w;
    parts[3] = std::max(0, w - wEncoding);
    parts[2] = std::max(0, parts[3] - wEol);
    parts[1] = std::max(0, parts[2] - wZoom);
    parts[0] = std::max(0, parts[1] - wPos);

    SendMessageW(app.hStatus, SB_SETPARTS, 5, reinterpret_cast<LPARAM>(parts));
}

void UpdateMenuStates(AppState& app, HMENU hMenu) {
    if (!hMenu || !app.hEdit) return;

    BOOL canUndo = SendMessageW(app.hEdit, EM_CANUNDO, 0, 0) != 0;
    DWORD selStart = 0, selEnd = 0;
    SendMessageW(app.hEdit, EM_GETSEL, reinterpret_cast<WPARAM>(&selStart), reinterpret_cast<LPARAM>(&selEnd));
    BOOL hasSel = (selEnd > selStart);
    BOOL hasText = GetWindowTextLengthW(app.hEdit) > 0;
    BOOL canPaste = IsClipboardFormatAvailable(CF_UNICODETEXT) || IsClipboardFormatAvailable(CF_TEXT);

    EnableMenuItem(hMenu, IDM_EDIT_UNDO, MF_BYCOMMAND | (canUndo ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(hMenu, IDM_EDIT_CUT, MF_BYCOMMAND | (hasSel ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(hMenu, IDM_EDIT_COPY, MF_BYCOMMAND | (hasSel ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(hMenu, IDM_EDIT_PASTE, MF_BYCOMMAND | (canPaste ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(hMenu, IDM_EDIT_DELETE, MF_BYCOMMAND | (hasSel ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(hMenu, IDM_EDIT_FIND, MF_BYCOMMAND | (hasText ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(hMenu, IDM_EDIT_FINDNEXT, MF_BYCOMMAND | (hasText ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(hMenu, IDM_EDIT_FINDPREV, MF_BYCOMMAND | (hasText ? MF_ENABLED : MF_GRAYED));
    // Faithful Win10 Notepad behavior: Go To disabled when Word Wrap is ON
    EnableMenuItem(hMenu, IDM_EDIT_GOTO, MF_BYCOMMAND | (!app.settings.wordWrap ? MF_ENABLED : MF_GRAYED));

    CheckMenuItem(hMenu, IDM_FORMAT_WORDWRAP, MF_BYCOMMAND | (app.settings.wordWrap ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(hMenu, IDM_VIEW_STATUSBAR, MF_BYCOMMAND | (app.settings.statusBar ? MF_CHECKED : MF_UNCHECKED));
}

INT_PTR CALLBACK AboutDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM /*lParam*/) {
    switch (msg) {
    case WM_INITDIALOG: {
        std::wstring ver = L"Version ";
        ver += NC_VERSION_STRING_W;
        SetDlgItemTextW(hDlg, IDC_ABOUT_VERSION, ver.c_str());
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL) {
            EndDialog(hDlg, LOWORD(wParam));
            return TRUE;
        }
        break;
    }
    return FALSE;
}

void HandleDropFiles(AppState& app, HDROP hDrop) {
    UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
    if (count > 0) {
        UINT chars = DragQueryFileW(hDrop, 0, nullptr, 0);
        if (chars > 0) {
            std::wstring path(chars, L'\0');
            DragQueryFileW(hDrop, 0, path.data(), chars + 1);
            if (ConfirmSaveIfModified(app)) {
                LoadFileIntoEditor(app, path, ForcedEncoding::Auto, false);
            }
        }
    }
    DragFinish(hDrop);
}

LRESULT CALLBACK MainWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        g_app.hMainWnd = hWnd;
        g_app.dpi = GetWindowDpiSafe(hWnd);

        g_app.hStatus = CreateWindowExW(
            0,
            STATUSCLASSNAMEW,
            nullptr,
            WS_CHILD | (g_app.settings.statusBar ? WS_VISIBLE : 0) | SBARS_SIZEGRIP,
            0, 0, 0, 0,
            hWnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_STATUSBAR)),
            g_app.hInstance,
            nullptr);

        CreateOrRecreateEditControl(g_app, false);
        DragAcceptFiles(hWnd, TRUE);
        UpdateWindowTitle(g_app);
        UpdateStatusBar(g_app);
        return 0;
    }

    case WM_SIZE:
        LayoutChildren(g_app);
        return 0;

    case WM_SETFOCUS:
        if (g_app.hEdit) SetFocus(g_app.hEdit);
        return 0;

    case WM_DPICHANGED: {
        g_app.dpi = HIWORD(wParam);
        const auto* suggested = reinterpret_cast<const RECT*>(lParam);
        if (suggested) {
            SetWindowPos(
                hWnd,
                nullptr,
                suggested->left,
                suggested->top,
                suggested->right - suggested->left,
                suggested->bottom - suggested->top,
                SWP_NOZORDER | SWP_NOACTIVATE);
        }
        ApplyFont(g_app);
        if (g_app.hEdit) {
            int margin = ScalePx(4, g_app.dpi);
            SendMessageW(g_app.hEdit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(margin, margin));
        }
        LayoutChildren(g_app);
        UpdateStatusBar(g_app);
        return 0;
    }

    case WM_INITMENUPOPUP:
        UpdateMenuStates(g_app, reinterpret_cast<HMENU>(wParam));
        return 0;

    case WM_DROPFILES:
        HandleDropFiles(g_app, reinterpret_cast<HDROP>(wParam));
        return 0;

    case WM_COMMAND: {
        WORD id = LOWORD(wParam);
        WORD code = HIWORD(wParam);

        if (id == IDC_MAIN_EDIT) {
            if (code == EN_CHANGE) {
                bool nowMod = SendMessageW(g_app.hEdit, EM_GETMODIFY, 0, 0) != 0;
                if (nowMod != g_app.modified) {
                    g_app.modified = nowMod;
                    UpdateWindowTitle(g_app);
                }
                UpdateStatusBar(g_app);
            } else if (code == EN_ERRSPACE || code == EN_MAXTEXT) {
                MessageBoxW(hWnd, L"Insufficient memory to complete the operation.", NC_APP_NAME_W, MB_OK | MB_ICONWARNING);
            }
            return 0;
        }

        switch (id) {
        // File
        case IDM_FILE_NEW:        NewDocument(g_app); return 0;
        case IDM_FILE_NEWWINDOW:  LaunchNewWindow(); return 0;
        case IDM_FILE_OPEN:       OpenFileDialogAndLoad(g_app); return 0;
        case IDM_FILE_SAVE:       SaveCurrentFile(g_app); return 0;
        case IDM_FILE_SAVEAS:     SaveFileAs(g_app); return 0;
        case IDM_FILE_PAGESETUP:  ShowPageSetupDialog(g_app); return 0;
        case IDM_FILE_PRINT:      PrintDocumentInteractive(g_app); return 0;
        case IDM_FILE_EXIT:       SendMessageW(hWnd, WM_CLOSE, 0, 0); return 0;

        // Edit
        case IDM_EDIT_UNDO:
            if (g_app.hEdit) SendMessageW(g_app.hEdit, WM_UNDO, 0, 0);
            return 0;
        case IDM_EDIT_CUT:
            if (g_app.hEdit) SendMessageW(g_app.hEdit, WM_CUT, 0, 0);
            return 0;
        case IDM_EDIT_COPY:
            if (g_app.hEdit) SendMessageW(g_app.hEdit, WM_COPY, 0, 0);
            return 0;
        case IDM_EDIT_PASTE:
            if (g_app.hEdit) SendMessageW(g_app.hEdit, WM_PASTE, 0, 0);
            return 0;
        case IDM_EDIT_DELETE:
            if (g_app.hEdit) SendMessageW(g_app.hEdit, WM_CLEAR, 0, 0);
            return 0;
        case IDM_EDIT_FIND:
            ShowFindDialog(g_app);
            return 0;
        case IDM_EDIT_FINDNEXT:
            ExecuteFindNext(g_app, true, true);
            return 0;
        case IDM_EDIT_FINDPREV:
            ExecuteFindNext(g_app, false, true);
            return 0;
        case IDM_EDIT_REPLACE:
            ShowReplaceDialog(g_app);
            return 0;
        case IDM_EDIT_GOTO:
            if (!g_app.settings.wordWrap) {
                ShowGoToDialog(g_app);
            }
            return 0;
        case IDM_EDIT_SELECTALL:
            if (g_app.hEdit) {
                SendMessageW(g_app.hEdit, EM_SETSEL, 0, -1);
                UpdateStatusBar(g_app);
            }
            return 0;
        case IDM_EDIT_TIMEDATE:
            InsertTimeDate(g_app);
            return 0;

        // Format
        case IDM_FORMAT_WORDWRAP:
            ToggleWordWrap(g_app);
            return 0;
        case IDM_FORMAT_FONT:
            ChooseEditorFont(g_app);
            return 0;

        // View
        case IDM_VIEW_ZOOMIN:
            AdjustZoom(g_app, 10);
            return 0;
        case IDM_VIEW_ZOOMOUT:
            AdjustZoom(g_app, -10);
            return 0;
        case IDM_VIEW_ZOOMRESET:
            ResetZoom(g_app);
            return 0;
        case IDM_VIEW_STATUSBAR:
            g_app.settings.statusBar = !g_app.settings.statusBar;
            if (g_app.hStatus) {
                ShowWindow(g_app.hStatus, g_app.settings.statusBar ? SW_SHOW : SW_HIDE);
            }
            LayoutChildren(g_app);
            UpdateStatusBar(g_app);
            return 0;

        // Help
        case IDM_HELP_ABOUT:
            DialogBoxW(g_app.hInstance, MAKEINTRESOURCEW(IDD_ABOUT), hWnd, AboutDlgProc);
            return 0;
        }
        break;
    }

    case WM_CLOSE:
        if (!ConfirmSaveIfModified(g_app)) {
            return 0;
        }
        SaveSettings(g_app);
        DestroyWindow(hWnd);
        return 0;

    case WM_QUERYENDSESSION:
        return ConfirmSaveIfModified(g_app) ? TRUE : FALSE;

    case WM_DESTROY:
        if (g_app.hFont) {
            DeleteObject(g_app.hFont);
            g_app.hFont = nullptr;
        }
        if (g_app.settings.pageSetup.hDevMode) {
            GlobalFree(g_app.settings.pageSetup.hDevMode);
            g_app.settings.pageSetup.hDevMode = nullptr;
        }
        if (g_app.settings.pageSetup.hDevNames) {
            GlobalFree(g_app.settings.pageSetup.hDevNames);
            g_app.settings.pageSetup.hDevNames = nullptr;
        }
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

} // namespace

void UpdateWindowTitle(AppState& app) {
    if (!app.hMainWnd) return;
    std::wstring title;
    if (app.modified) {
        title.push_back(L'*');
    }
    title += GetDisplayFileName(app.filePath);
    title += L" - ";
    title += NC_APP_NAME_W;
    SetWindowTextW(app.hMainWnd, title.c_str());
}

void UpdateStatusBar(AppState& app) {
    if (!app.hStatus || !app.settings.statusBar) return;

    int line = 1, col = 1;
    GetCaretLineCol(app, line, col);

    std::wstring posText = L"  Ln " + std::to_wstring(line) + L", Col " + std::to_wstring(col);
    std::wstring zoomText = L" " + std::to_wstring(app.zoomPercent) + L"%";
    std::wstring eolText = std::wstring(L" ") + LineEndingDisplayName(app.lineEnding);
    std::wstring encText = std::wstring(L" ") + EncodingDisplayName(app.encoding);

    SendMessageW(app.hStatus, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(L""));
    SendMessageW(app.hStatus, SB_SETTEXTW, 1, reinterpret_cast<LPARAM>(posText.c_str()));
    SendMessageW(app.hStatus, SB_SETTEXTW, 2, reinterpret_cast<LPARAM>(zoomText.c_str()));
    SendMessageW(app.hStatus, SB_SETTEXTW, 3, reinterpret_cast<LPARAM>(eolText.c_str()));
    SendMessageW(app.hStatus, SB_SETTEXTW, 4, reinterpret_cast<LPARAM>(encText.c_str()));
}

void LayoutChildren(AppState& app) {
    if (!app.hMainWnd) return;
    RECT rc{};
    GetClientRect(app.hMainWnd, &rc);

    int statusHeight = 0;
    if (app.hStatus && app.settings.statusBar) {
        SendMessageW(app.hStatus, WM_SIZE, 0, 0);
        UpdateStatusBarParts(app);
        RECT sbRc{};
        GetWindowRect(app.hStatus, &sbRc);
        statusHeight = sbRc.bottom - sbRc.top;
    }

    if (app.hEdit) {
        MoveWindow(
            app.hEdit,
            0,
            0,
            rc.right - rc.left,
            std::max(0L, (rc.bottom - rc.top) - statusHeight),
            TRUE);
    }
}

void ApplyFont(AppState& app) {
    int scaledTenths = MulDiv(app.settings.fontPointTenths, app.zoomPercent, 100);
    scaledTenths = std::clamp(scaledTenths, 20, 3600);

    LOGFONTW lf{};
    lf.lfHeight = -MulDiv(scaledTenths, static_cast<int>(app.dpi), 720);
    lf.lfWeight = app.settings.fontWeight;
    lf.lfItalic = app.settings.fontItalic ? TRUE : FALSE;
    lf.lfCharSet = app.settings.fontCharSet;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcsncpy_s(lf.lfFaceName, app.settings.fontFace.c_str(), _TRUNCATE);

    HFONT newFont = CreateFontIndirectW(&lf);
    if (!newFont) return;

    if (app.hEdit) {
        SendMessageW(app.hEdit, WM_SETFONT, reinterpret_cast<WPARAM>(newFont), TRUE);
    }
    if (app.hFont) {
        DeleteObject(app.hFont);
    }
    app.hFont = newFont;
}

} // namespace nc

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE /*hPrev*/, LPWSTR /*lpCmdLine*/, int nCmdShow) {
    using namespace nc;

    HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_BAR_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    g_app.hInstance = hInstance;
    LoadSettings(g_app.settings);

    CommandLineArgs args = ParseCommandLine(GetCommandLineW());

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInstance;
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_NOTEPAD));
    wc.hIconSm = static_cast<HICON>(LoadImageW(
        hInstance, MAKEINTRESOURCEW(IDI_NOTEPAD), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    wc.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszMenuName = MAKEINTRESOURCEW(IDR_MAINMENU);
    wc.lpszClassName = kWindowClassName;

    if (!RegisterClassExW(&wc)) {
        if (SUCCEEDED(hrCom)) CoUninitialize();
        return 1;
    }

    int x = g_app.settings.windowX;
    int y = g_app.settings.windowY;
    int w = g_app.settings.windowW;
    int h = g_app.settings.windowH;
    ClampWindowRectToMonitor(x, y, w, h);

    HWND hWnd = CreateWindowExW(
        0,
        kWindowClassName,
        L"Untitled - Notepad",
        WS_OVERLAPPEDWINDOW,
        x, y, w, h,
        nullptr,
        nullptr,
        hInstance,
        nullptr);

    if (!hWnd) {
        if (SUCCEEDED(hrCom)) CoUninitialize();
        return 1;
    }

    // Handle /P and /PT print-and-exit CLI modes cleanly without popping a persistent window
    if ((args.mode == LaunchMode::PrintDefault || args.mode == LaunchMode::PrintTo) && !args.filePath.empty()) {
        if (LoadFileIntoEditor(g_app, args.filePath, args.forcedEncoding, false)) {
            if (args.mode == LaunchMode::PrintDefault) {
                PrintDocumentDirect(g_app);
            } else {
                PrintDocumentDirect(g_app, args.printerName, args.driverName, args.portName);
            }
        }
        DestroyWindow(hWnd);
        if (SUCCEEDED(hrCom)) CoUninitialize();
        return 0;
    }

    int showCmd = nCmdShow;
    if (showCmd == SW_SHOWNORMAL && g_app.settings.maximized) {
        showCmd = SW_SHOWMAXIMIZED;
    }
    ShowWindow(hWnd, showCmd);
    UpdateWindow(hWnd);

    if (!args.filePath.empty()) {
        LoadFileIntoEditor(g_app, args.filePath, args.forcedEncoding, true);
    }

    HACCEL hAccel = LoadAcceleratorsW(hInstance, MAKEINTRESOURCEW(IDR_ACCEL));

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (g_app.hFindDlg && IsDialogMessageW(g_app.hFindDlg, &msg)) {
            continue;
        }
        if (g_app.hReplaceDlg && IsDialogMessageW(g_app.hReplaceDlg, &msg)) {
            continue;
        }
        if (hAccel && TranslateAcceleratorW(hWnd, hAccel, &msg)) {
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (SUCCEEDED(hrCom)) {
        CoUninitialize();
    }
    return static_cast<int>(msg.wParam);
}
