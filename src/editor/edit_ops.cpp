#include "edit_ops.h"
#include "resource.h"

#include <commctrl.h>
#include <commdlg.h>

#include <algorithm>
#include <cwctype>

namespace nc {

namespace {

bool IsWordChar(wchar_t ch) {
    return std::iswalnum(ch) != 0 || ch == L'_';
}

void HandleCtrlBackspace(HWND hEdit) {
    DWORD selStart = 0, selEnd = 0;
    SendMessageW(hEdit, EM_GETSEL, reinterpret_cast<WPARAM>(&selStart), reinterpret_cast<LPARAM>(&selEnd));
    if (selStart != selEnd) {
        SendMessageW(hEdit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L""));
        return;
    }
    if (selStart == 0) {
        return;
    }

    std::wstring text = GetEditText(hEdit);
    if (selStart > text.size()) {
        selStart = static_cast<DWORD>(text.size());
    }

    size_t pos = selStart;
    // Skip trailing horizontal whitespace before caret (stop at newline)
    if (pos > 0 && (text[pos - 1] == L' ' || text[pos - 1] == L'\t')) {
        while (pos > 0 && (text[pos - 1] == L' ' || text[pos - 1] == L'\t')) {
            --pos;
        }
    }
    if (pos > 0) {
        if (text[pos - 1] == L'\n') {
            --pos;
            if (pos > 0 && text[pos - 1] == L'\r') --pos;
        } else if (IsWordChar(text[pos - 1])) {
            while (pos > 0 && IsWordChar(text[pos - 1])) {
                --pos;
            }
        } else {
            while (pos > 0 && !IsWordChar(text[pos - 1])
                   && text[pos - 1] != L' ' && text[pos - 1] != L'\t'
                   && text[pos - 1] != L'\r' && text[pos - 1] != L'\n') {
                --pos;
            }
        }
    }

    SendMessageW(hEdit, EM_SETSEL, static_cast<WPARAM>(pos), static_cast<LPARAM>(selStart));
    SendMessageW(hEdit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L""));
}

// Guaranteed plain-text paste: reads CF_UNICODETEXT (or CF_TEXT) only,
// strips any rich formatting inherently, and normalizes LF/CR to CRLF.
void HandlePlainTextPaste(HWND hEdit, AppState& app) {
    if (!OpenClipboard(hEdit)) {
        return;
    }

    std::wstring pasted;
    bool hasText = false;

    if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
        HANDLE hData = GetClipboardData(CF_UNICODETEXT);
        if (hData) {
            const wchar_t* raw = static_cast<const wchar_t*>(GlobalLock(hData));
            if (raw) {
                pasted.assign(raw);
                hasText = true;
                GlobalUnlock(hData);
            }
        }
    } else if (IsClipboardFormatAvailable(CF_TEXT)) {
        HANDLE hData = GetClipboardData(CF_TEXT);
        if (hData) {
            const char* raw = static_cast<const char*>(GlobalLock(hData));
            if (raw) {
                int needed = MultiByteToWideChar(CP_ACP, 0, raw, -1, nullptr, 0);
                if (needed > 1) {
                    pasted.resize(static_cast<size_t>(needed - 1));
                    MultiByteToWideChar(CP_ACP, 0, raw, -1, pasted.data(), needed - 1);
                }
                hasText = true;
                GlobalUnlock(hData);
            }
        }
    }

    CloseClipboard();

    if (!hasText) {
        return;
    }

    std::wstring normalized = NormalizeLineEndingsForEdit(pasted);
    SendMessageW(hEdit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(normalized.c_str()));
    UpdateStatusBar(app);
}

LRESULT CALLBACK EditSubclassProc(
    HWND hWnd,
    UINT msg,
    WPARAM wParam,
    LPARAM lParam,
    UINT_PTR uIdSubclass,
    DWORD_PTR dwRefData) {
    auto* app = reinterpret_cast<AppState*>(dwRefData);

    switch (msg) {
    case WM_PASTE:
        if (app) {
            HandlePlainTextPaste(hWnd, *app);
            return 0;
        }
        break;

    case WM_KEYDOWN:
        if (wParam == VK_BACK && (GetKeyState(VK_CONTROL) & 0x8000) != 0) {
            HandleCtrlBackspace(hWnd);
            if (app) UpdateStatusBar(*app);
            return 0;
        }
        break;

    case WM_CHAR:
        // Suppress the DEL (0x7F) glyph Win32 EDIT inserts on Ctrl+Backspace
        if (wParam == 0x7F) {
            return 0;
        }
        break;

    case WM_MOUSEWHEEL:
        if (app && (GET_KEYSTATE_WPARAM(wParam) & MK_CONTROL) != 0) {
            short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (delta > 0) AdjustZoom(*app, 10);
            else if (delta < 0) AdjustZoom(*app, -10);
            return 0;
        }
        break;

    case WM_KEYUP:
    case WM_LBUTTONUP:
    case WM_LBUTTONDOWN:
    case WM_RBUTTONUP: {
        LRESULT r = DefSubclassProc(hWnd, msg, wParam, lParam);
        if (app) UpdateStatusBar(*app);
        return r;
    }

    case WM_MOUSEMOVE: {
        LRESULT r = DefSubclassProc(hWnd, msg, wParam, lParam);
        if (app && (wParam & MK_LBUTTON) != 0) {
            UpdateStatusBar(*app);
        }
        return r;
    }

    case WM_NCDESTROY:
        RemoveWindowSubclass(hWnd, EditSubclassProc, uIdSubclass);
        break;
    }

    return DefSubclassProc(hWnd, msg, wParam, lParam);
}

} // namespace

std::wstring GetEditText(HWND hEdit) {
    if (!hEdit) return {};
    int len = GetWindowTextLengthW(hEdit);
    if (len <= 0) return {};
    std::wstring text(static_cast<size_t>(len), L'\0');
    GetWindowTextW(hEdit, text.data(), len + 1);
    return text;
}

void SetEditTextClean(AppState& app, const std::wstring& text) {
    if (!app.hEdit) return;
    SetWindowTextW(app.hEdit, text.c_str());
    SendMessageW(app.hEdit, EM_SETMODIFY, FALSE, 0);
    SendMessageW(app.hEdit, EM_EMPTYUNDOBUFFER, 0, 0);
    SendMessageW(app.hEdit, EM_SETSEL, 0, 0);
    app.modified = false;
    UpdateWindowTitle(app);
    UpdateStatusBar(app);
}

bool CreateOrRecreateEditControl(AppState& app, bool preserveContent) {
    std::wstring savedText;
    DWORD selStart = 0, selEnd = 0;
    bool wasModified = app.modified;
    HWND oldEdit = app.hEdit;

    if (preserveContent && oldEdit) {
        savedText = GetEditText(oldEdit);
        SendMessageW(oldEdit, EM_GETSEL, reinterpret_cast<WPARAM>(&selStart), reinterpret_cast<LPARAM>(&selEnd));
        wasModified = (SendMessageW(oldEdit, EM_GETMODIFY, 0, 0) != 0) || app.modified;
    }

    DWORD style = WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_NOHIDESEL | ES_LEFT;
    if (!app.settings.wordWrap) {
        style |= WS_HSCROLL | ES_AUTOHSCROLL;
    }

    HWND newEdit = CreateWindowExW(
        0,
        L"EDIT",
        L"",
        style,
        0, 0, 100, 100,
        app.hMainWnd,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MAIN_EDIT)),
        app.hInstance,
        nullptr);

    if (!newEdit) {
        return false;
    }

    // Remove classic 30KB edit control limit (~2GB max)
    SendMessageW(newEdit, EM_SETLIMITTEXT, 0, 0);

    // Subtle classic Win10 left/right inner padding
    int margin = MulDiv(4, static_cast<int>(app.dpi), 96);
    SendMessageW(newEdit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(margin, margin));

    SetWindowSubclass(newEdit, EditSubclassProc, 1, reinterpret_cast<DWORD_PTR>(&app));

    app.hEdit = newEdit;
    ApplyFont(app);
    LayoutChildren(app);

    if (preserveContent) {
        SetWindowTextW(newEdit, savedText.c_str());
        SendMessageW(newEdit, EM_SETSEL, static_cast<WPARAM>(selStart), static_cast<LPARAM>(selEnd));
        SendMessageW(newEdit, EM_SCROLLCARET, 0, 0);
        SendMessageW(newEdit, EM_SETMODIFY, wasModified ? TRUE : FALSE, 0);
        app.modified = wasModified;
    }

    if (oldEdit) {
        DestroyWindow(oldEdit);
    }

    SetFocus(newEdit);
    UpdateWindowTitle(app);
    UpdateStatusBar(app);
    return true;
}

void ToggleWordWrap(AppState& app) {
    app.settings.wordWrap = !app.settings.wordWrap;
    CreateOrRecreateEditControl(app, true);
}

void AdjustZoom(AppState& app, int deltaPercent) {
    int next = std::clamp(app.zoomPercent + deltaPercent, 10, 500);
    if (next != app.zoomPercent) {
        app.zoomPercent = next;
        ApplyFont(app);
        UpdateStatusBar(app);
    }
}

void ResetZoom(AppState& app) {
    if (app.zoomPercent != 100) {
        app.zoomPercent = 100;
        ApplyFont(app);
        UpdateStatusBar(app);
    }
}

void ChooseEditorFont(AppState& app) {
    LOGFONTW lf{};
    lf.lfHeight = -MulDiv(app.settings.fontPointTenths, static_cast<int>(app.dpi), 720);
    lf.lfWeight = app.settings.fontWeight;
    lf.lfItalic = app.settings.fontItalic ? TRUE : FALSE;
    lf.lfCharSet = app.settings.fontCharSet;
    wcsncpy_s(lf.lfFaceName, app.settings.fontFace.c_str(), _TRUNCATE);

    CHOOSEFONTW cf{};
    cf.lStructSize = sizeof(cf);
    cf.hwndOwner = app.hMainWnd;
    cf.lpLogFont = &lf;
    cf.Flags = CF_SCREENFONTS | CF_INITTOLOGFONTSTRUCT | CF_FORCEFONTEXIST;

    if (ChooseFontW(&cf)) {
        app.settings.fontFace = lf.lfFaceName;
        app.settings.fontPointTenths = std::clamp(cf.iPointSize, 40, 720);
        app.settings.fontWeight = lf.lfWeight;
        app.settings.fontItalic = (lf.lfItalic != 0);
        app.settings.fontCharSet = lf.lfCharSet;
        ApplyFont(app);
    }
}

std::wstring FormatCurrentTimeDate() {
    wchar_t timeBuf[64]{};
    wchar_t dateBuf[64]{};
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, nullptr, nullptr, timeBuf, 64);
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, nullptr, nullptr, dateBuf, 64, nullptr);

    std::wstring result = timeBuf;
    if (!result.empty() && dateBuf[0] != L'\0') {
        result.push_back(L' ');
    }
    result += dateBuf;
    return result;
}

void InsertTimeDate(AppState& app) {
    if (!app.hEdit) return;
    std::wstring stamp = FormatCurrentTimeDate();
    SendMessageW(app.hEdit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(stamp.c_str()));
    UpdateStatusBar(app);
}

void GetCaretLineCol(const AppState& app, int& outLine, int& outCol) {
    outLine = 1;
    outCol = 1;
    if (!app.hEdit) return;

    DWORD selStart = 0, selEnd = 0;
    SendMessageW(app.hEdit, EM_GETSEL, reinterpret_cast<WPARAM>(&selStart), reinterpret_cast<LPARAM>(&selEnd));

    // Use the active caret end (selEnd) just like classic Notepad
    DWORD caret = selEnd;

    if (!app.settings.wordWrap) {
        LRESULT lineIdx = SendMessageW(app.hEdit, EM_LINEFROMCHAR, static_cast<WPARAM>(caret), 0);
        LRESULT lineStart = SendMessageW(app.hEdit, EM_LINEINDEX, static_cast<WPARAM>(lineIdx), 0);
        if (lineIdx >= 0 && lineStart >= 0) {
            outLine = static_cast<int>(lineIdx) + 1;
            outCol = static_cast<int>(caret - static_cast<DWORD>(lineStart)) + 1;
        }
        return;
    }

    // Word Wrap ON: compute logical CRLF line & column accurately
    std::wstring text = GetEditText(app.hEdit);
    size_t limit = std::min<size_t>(caret, text.size());
    int line = 1;
    size_t lastLineStart = 0;
    for (size_t i = 0; i < limit; ++i) {
        if (text[i] == L'\n') {
            ++line;
            lastLineStart = i + 1;
        }
    }
    outLine = line;
    outCol = static_cast<int>(limit - lastLineStart) + 1;
}

int GetLogicalLineCount(const AppState& app) {
    if (!app.hEdit) return 1;
    if (!app.settings.wordWrap) {
        return std::max(1, static_cast<int>(SendMessageW(app.hEdit, EM_GETLINECOUNT, 0, 0)));
    }
    std::wstring text = GetEditText(app.hEdit);
    int lines = 1;
    for (wchar_t ch : text) {
        if (ch == L'\n') ++lines;
    }
    return lines;
}

bool GoToLogicalLine(AppState& app, int targetLineOneBased) {
    if (!app.hEdit || targetLineOneBased < 1) return false;

    if (!app.settings.wordWrap) {
        int total = static_cast<int>(SendMessageW(app.hEdit, EM_GETLINECOUNT, 0, 0));
        if (targetLineOneBased > total) {
            return false;
        }
        LRESULT charIdx = SendMessageW(app.hEdit, EM_LINEINDEX, static_cast<WPARAM>(targetLineOneBased - 1), 0);
        if (charIdx < 0) return false;
        SendMessageW(app.hEdit, EM_SETSEL, static_cast<WPARAM>(charIdx), static_cast<LPARAM>(charIdx));
        SendMessageW(app.hEdit, EM_SCROLLCARET, 0, 0);
        SetFocus(app.hEdit);
        UpdateStatusBar(app);
        return true;
    }

    std::wstring text = GetEditText(app.hEdit);
    int line = 1;
    size_t pos = 0;
    while (line < targetLineOneBased && pos < text.size()) {
        if (text[pos] == L'\n') {
            ++line;
        }
        ++pos;
    }
    if (line != targetLineOneBased) {
        return false;
    }
    SendMessageW(app.hEdit, EM_SETSEL, static_cast<WPARAM>(pos), static_cast<LPARAM>(pos));
    SendMessageW(app.hEdit, EM_SCROLLCARET, 0, 0);
    SetFocus(app.hEdit);
    UpdateStatusBar(app);
    return true;
}

} // namespace nc
