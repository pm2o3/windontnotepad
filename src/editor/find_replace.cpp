#include "find_replace.h"
#include "edit_ops.h"
#include "resource.h"
#include "../common/version.h"

#include <algorithm>

namespace nc {

namespace {

// In-place, length-preserving Unicode lowercase (unlike std::towlower in the default "C" locale,
// which only folds ASCII A-Z and misses accented, Greek, and Cyrillic letters).
std::wstring FoldCase(std::wstring s) {
    if (!s.empty()) {
        CharLowerBuffW(s.data(), static_cast<DWORD>(s.size()));
    }
    return s;
}

bool MatchesAt(const std::wstring& haystack, size_t pos, const std::wstring& needle) {
    return haystack.compare(pos, needle.size(), needle) == 0;
}

std::wstring GetDlgItemString(HWND hDlg, int ctrlId) {
    HWND hCtrl = GetDlgItem(hDlg, ctrlId);
    if (!hCtrl) return {};
    int len = GetWindowTextLengthW(hCtrl);
    if (len <= 0) return {};
    std::wstring s(static_cast<size_t>(len), L'\0');
    GetWindowTextW(hCtrl, s.data(), len + 1);
    return s;
}

void UpdateFindDialogButtons(HWND hDlg) {
    HWND hEdit = GetDlgItem(hDlg, IDC_FIND_WHAT);
    bool hasText = hEdit && GetWindowTextLengthW(hEdit) > 0;
    EnableWindow(GetDlgItem(hDlg, IDC_BTN_FINDNEXT), hasText ? TRUE : FALSE);
    if (HWND hRep = GetDlgItem(hDlg, IDC_BTN_REPLACE)) {
        EnableWindow(hRep, hasText ? TRUE : FALSE);
    }
    if (HWND hRepAll = GetDlgItem(hDlg, IDC_BTN_REPLACEALL)) {
        EnableWindow(hRepAll, hasText ? TRUE : FALSE);
    }
}

void SyncSearchSettingsFromFindDlg(AppState& app, HWND hDlg) {
    app.settings.searchText = GetDlgItemString(hDlg, IDC_FIND_WHAT);
    app.settings.matchCase = (IsDlgButtonChecked(hDlg, IDC_MATCH_CASE) == BST_CHECKED);
    app.settings.wrapAround = (IsDlgButtonChecked(hDlg, IDC_WRAP_AROUND) == BST_CHECKED);
    app.settings.searchDown = (IsDlgButtonChecked(hDlg, IDC_DIR_DOWN) == BST_CHECKED);
}

void SyncSearchSettingsFromReplaceDlg(AppState& app, HWND hDlg) {
    app.settings.searchText = GetDlgItemString(hDlg, IDC_FIND_WHAT);
    app.settings.replaceText = GetDlgItemString(hDlg, IDC_REPLACE_WITH);
    app.settings.matchCase = (IsDlgButtonChecked(hDlg, IDC_MATCH_CASE) == BST_CHECKED);
    app.settings.wrapAround = (IsDlgButtonChecked(hDlg, IDC_WRAP_AROUND) == BST_CHECKED);
}

void ShowNotFoundMessage(HWND hParent, const std::wstring& needle) {
    std::wstring msg = L"Cannot find \"" + needle + L"\"";
    MessageBoxW(hParent, msg.c_str(), NC_APP_NAME_W, MB_OK | MB_ICONINFORMATION);
}

// Prefills search box from current single-line selection if available (classic Win10 Notepad UX)
void SeedSearchFromSelection(AppState& app) {
    if (!app.hEdit) return;
    DWORD selStart = 0, selEnd = 0;
    SendMessageW(app.hEdit, EM_GETSEL, reinterpret_cast<WPARAM>(&selStart), reinterpret_cast<LPARAM>(&selEnd));
    if (selEnd > selStart && (selEnd - selStart) <= 256) {
        std::wstring text = GetEditText(app.hEdit);
        if (selEnd <= text.size()) {
            std::wstring sub = text.substr(selStart, selEnd - selStart);
            if (sub.find(L'\r') == std::wstring::npos && sub.find(L'\n') == std::wstring::npos) {
                app.settings.searchText = sub;
            }
        }
    }
}

INT_PTR CALLBACK FindDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* app = reinterpret_cast<AppState*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));

    switch (msg) {
    case WM_INITDIALOG: {
        app = reinterpret_cast<AppState*>(lParam);
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        SetDlgItemTextW(hDlg, IDC_FIND_WHAT, app->settings.searchText.c_str());
        CheckDlgButton(hDlg, IDC_MATCH_CASE, app->settings.matchCase ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hDlg, IDC_WRAP_AROUND, app->settings.wrapAround ? BST_CHECKED : BST_UNCHECKED);
        CheckRadioButton(hDlg, IDC_DIR_UP, IDC_DIR_DOWN, app->settings.searchDown ? IDC_DIR_DOWN : IDC_DIR_UP);
        UpdateFindDialogButtons(hDlg);
        SendDlgItemMessageW(hDlg, IDC_FIND_WHAT, EM_SETSEL, 0, -1);
        SetFocus(GetDlgItem(hDlg, IDC_FIND_WHAT));
        return FALSE;
    }

    case WM_COMMAND:
        if (!app) break;
        switch (LOWORD(wParam)) {
        case IDC_FIND_WHAT:
            if (HIWORD(wParam) == EN_CHANGE) {
                UpdateFindDialogButtons(hDlg);
            }
            return TRUE;

        case IDC_BTN_FINDNEXT:
        case IDOK:
            SyncSearchSettingsFromFindDlg(*app, hDlg);
            if (!app->settings.searchText.empty()) {
                if (!ExecuteFindNext(*app, app->settings.searchDown, false)) {
                    ShowNotFoundMessage(hDlg, app->settings.searchText);
                }
            }
            return TRUE;

        case IDCANCEL:
            SyncSearchSettingsFromFindDlg(*app, hDlg);
            DestroyWindow(hDlg);
            return TRUE;
        }
        break;

    case WM_DESTROY:
        if (app && app->hFindDlg == hDlg) {
            app->hFindDlg = nullptr;
        }
        return TRUE;
    }
    return FALSE;
}

INT_PTR CALLBACK ReplaceDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* app = reinterpret_cast<AppState*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));

    switch (msg) {
    case WM_INITDIALOG: {
        app = reinterpret_cast<AppState*>(lParam);
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        SetDlgItemTextW(hDlg, IDC_FIND_WHAT, app->settings.searchText.c_str());
        SetDlgItemTextW(hDlg, IDC_REPLACE_WITH, app->settings.replaceText.c_str());
        CheckDlgButton(hDlg, IDC_MATCH_CASE, app->settings.matchCase ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hDlg, IDC_WRAP_AROUND, app->settings.wrapAround ? BST_CHECKED : BST_UNCHECKED);
        UpdateFindDialogButtons(hDlg);
        SendDlgItemMessageW(hDlg, IDC_FIND_WHAT, EM_SETSEL, 0, -1);
        SetFocus(GetDlgItem(hDlg, IDC_FIND_WHAT));
        return FALSE;
    }

    case WM_COMMAND:
        if (!app) break;
        switch (LOWORD(wParam)) {
        case IDC_FIND_WHAT:
            if (HIWORD(wParam) == EN_CHANGE) {
                UpdateFindDialogButtons(hDlg);
            }
            return TRUE;

        case IDC_BTN_FINDNEXT:
        case IDOK:
            SyncSearchSettingsFromReplaceDlg(*app, hDlg);
            if (!app->settings.searchText.empty()) {
                if (!ExecuteFindNext(*app, true, false)) {
                    ShowNotFoundMessage(hDlg, app->settings.searchText);
                }
            }
            return TRUE;

        case IDC_BTN_REPLACE: {
            SyncSearchSettingsFromReplaceDlg(*app, hDlg);
            if (app->settings.searchText.empty() || !app->hEdit) return TRUE;

            // If current selection already matches searchText, replace it first
            DWORD selStart = 0, selEnd = 0;
            SendMessageW(app->hEdit, EM_GETSEL, reinterpret_cast<WPARAM>(&selStart), reinterpret_cast<LPARAM>(&selEnd));
            std::wstring text = GetEditText(app->hEdit);
            if (selEnd > selStart && selEnd <= text.size()
                && (selEnd - selStart) == app->settings.searchText.size()
                && (app->settings.matchCase
                    ? text.compare(selStart, selEnd - selStart, app->settings.searchText) == 0
                    : FoldCase(text.substr(selStart, selEnd - selStart)) == FoldCase(app->settings.searchText))) {
                SendMessageW(app->hEdit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(app->settings.replaceText.c_str()));
                app->modified = true;
                UpdateWindowTitle(*app);
                UpdateStatusBar(*app);
            }

            if (!ExecuteFindNext(*app, true, false)) {
                ShowNotFoundMessage(hDlg, app->settings.searchText);
            }
            return TRUE;
        }

        case IDC_BTN_REPLACEALL: {
            SyncSearchSettingsFromReplaceDlg(*app, hDlg);
            if (app->settings.searchText.empty() || !app->hEdit) return TRUE;

            std::wstring text = GetEditText(app->hEdit);
            size_t count = ReplaceAllInString(text, app->settings.searchText, app->settings.replaceText, app->settings.matchCase);
            if (count > 0) {
                // Use select-all + EM_REPLACESEL so Ctrl+Z can undo Replace All!
                SendMessageW(app->hEdit, EM_SETSEL, 0, -1);
                SendMessageW(app->hEdit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(text.c_str()));
                SendMessageW(app->hEdit, EM_SETSEL, 0, 0);
                app->modified = true;
                UpdateWindowTitle(*app);
                UpdateStatusBar(*app);
            }
            return TRUE;
        }

        case IDCANCEL:
            SyncSearchSettingsFromReplaceDlg(*app, hDlg);
            DestroyWindow(hDlg);
            return TRUE;
        }
        break;

    case WM_DESTROY:
        if (app && app->hReplaceDlg == hDlg) {
            app->hReplaceDlg = nullptr;
        }
        return TRUE;
    }
    return FALSE;
}

INT_PTR CALLBACK GoToDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* app = reinterpret_cast<AppState*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));

    switch (msg) {
    case WM_INITDIALOG: {
        app = reinterpret_cast<AppState*>(lParam);
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        int line = 1, col = 1;
        GetCaretLineCol(*app, line, col);
        SetDlgItemInt(hDlg, IDC_GOTO_LINE, static_cast<UINT>(line), FALSE);
        SendDlgItemMessageW(hDlg, IDC_GOTO_LINE, EM_SETSEL, 0, -1);
        SetFocus(GetDlgItem(hDlg, IDC_GOTO_LINE));
        return FALSE;
    }

    case WM_COMMAND:
        if (!app) break;
        if (LOWORD(wParam) == IDOK) {
            BOOL ok = FALSE;
            UINT lineNum = GetDlgItemInt(hDlg, IDC_GOTO_LINE, &ok, FALSE);
            int maxLines = GetLogicalLineCount(*app);
            if (!ok || lineNum < 1 || static_cast<int>(lineNum) > maxLines) {
                MessageBoxW(
                    hDlg,
                    L"The line number is beyond the total number of lines",
                    L"Notepad - Goto Line",
                    MB_OK | MB_ICONINFORMATION);
                SendDlgItemMessageW(hDlg, IDC_GOTO_LINE, EM_SETSEL, 0, -1);
                SetFocus(GetDlgItem(hDlg, IDC_GOTO_LINE));
                return TRUE;
            }
            GoToLogicalLine(*app, static_cast<int>(lineNum));
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

} // namespace

std::optional<SearchResult> FindTextInString(
    const std::wstring& haystack,
    const std::wstring& needle,
    size_t selStart,
    size_t selEnd,
    bool searchDown,
    bool matchCase,
    bool wrapAround) {
    if (needle.empty() || haystack.size() < needle.size()) {
        return std::nullopt;
    }
    if (!matchCase) {
        return FindTextInString(FoldCase(haystack), FoldCase(needle), selStart, selEnd, searchDown, true, wrapAround);
    }

    const size_t maxStart = haystack.size() - needle.size();
    selStart = std::min(selStart, haystack.size());
    selEnd = std::min(selEnd, haystack.size());

    if (searchDown) {
        size_t startPos = selEnd;
        for (size_t i = startPos; i <= maxStart; ++i) {
            if (MatchesAt(haystack, i, needle)) {
                return SearchResult{ i, needle.size() };
            }
        }
        if (wrapAround) {
            size_t wrapEnd = std::min(startPos, maxStart + 1);
            for (size_t i = 0; i < wrapEnd; ++i) {
                if (MatchesAt(haystack, i, needle)) {
                    return SearchResult{ i, needle.size() };
                }
            }
        }
    } else {
        // Search upward strictly before selStart
        if (selStart > 0) {
            size_t startPos = std::min(selStart - 1, maxStart);
            for (size_t i = startPos + 1; i-- > 0;) {
                if (MatchesAt(haystack, i, needle)) {
                    return SearchResult{ i, needle.size() };
                }
            }
        }
        if (wrapAround) {
            size_t stopAt = selStart;
            for (size_t i = maxStart + 1; i-- > stopAt;) {
                if (MatchesAt(haystack, i, needle)) {
                    return SearchResult{ i, needle.size() };
                }
            }
        }
    }

    return std::nullopt;
}

size_t ReplaceAllInString(
    std::wstring& text,
    const std::wstring& needle,
    const std::wstring& replacement,
    bool matchCase) {
    if (needle.empty() || text.size() < needle.size()) {
        return 0;
    }

    // Match against case-folded copies while copying unmatched text from the original string.
    const std::wstring searchHaystack = matchCase ? text : FoldCase(text);
    const std::wstring searchNeedle = matchCase ? needle : FoldCase(needle);

    std::wstring out;
    out.reserve(text.size());
    size_t count = 0;
    size_t i = 0;
    while (i < text.size()) {
        if (MatchesAt(searchHaystack, i, searchNeedle)) {
            out.append(replacement);
            i += needle.size();
            ++count;
        } else {
            out.push_back(text[i]);
            ++i;
        }
    }
    if (count > 0) {
        text = std::move(out);
    }
    return count;
}

void ShowFindDialog(AppState& app) {
    if (app.hReplaceDlg) {
        DestroyWindow(app.hReplaceDlg);
    }
    SeedSearchFromSelection(app);
    if (app.hFindDlg) {
        SetDlgItemTextW(app.hFindDlg, IDC_FIND_WHAT, app.settings.searchText.c_str());
        SetActiveWindow(app.hFindDlg);
        SetFocus(GetDlgItem(app.hFindDlg, IDC_FIND_WHAT));
        return;
    }
    app.hFindDlg = CreateDialogParamW(
        app.hInstance,
        MAKEINTRESOURCEW(IDD_FIND),
        app.hMainWnd,
        FindDlgProc,
        reinterpret_cast<LPARAM>(&app));
    if (app.hFindDlg) {
        ShowWindow(app.hFindDlg, SW_SHOW);
    }
}

void ShowReplaceDialog(AppState& app) {
    if (app.hFindDlg) {
        DestroyWindow(app.hFindDlg);
    }
    SeedSearchFromSelection(app);
    if (app.hReplaceDlg) {
        SetDlgItemTextW(app.hReplaceDlg, IDC_FIND_WHAT, app.settings.searchText.c_str());
        SetActiveWindow(app.hReplaceDlg);
        SetFocus(GetDlgItem(app.hReplaceDlg, IDC_FIND_WHAT));
        return;
    }
    app.hReplaceDlg = CreateDialogParamW(
        app.hInstance,
        MAKEINTRESOURCEW(IDD_REPLACE),
        app.hMainWnd,
        ReplaceDlgProc,
        reinterpret_cast<LPARAM>(&app));
    if (app.hReplaceDlg) {
        ShowWindow(app.hReplaceDlg, SW_SHOW);
    }
}

void ShowGoToDialog(AppState& app) {
    DialogBoxParamW(
        app.hInstance,
        MAKEINTRESOURCEW(IDD_GOTO),
        app.hMainWnd,
        GoToDlgProc,
        reinterpret_cast<LPARAM>(&app));
}

bool ExecuteFindNext(AppState& app, bool searchDown, bool showNotFoundDialog) {
    if (!app.hEdit) return false;
    if (app.settings.searchText.empty()) {
        ShowFindDialog(app);
        return false;
    }

    DWORD selStart = 0, selEnd = 0;
    SendMessageW(app.hEdit, EM_GETSEL, reinterpret_cast<WPARAM>(&selStart), reinterpret_cast<LPARAM>(&selEnd));
    std::wstring text = GetEditText(app.hEdit);

    auto found = FindTextInString(
        text,
        app.settings.searchText,
        selStart,
        selEnd,
        searchDown,
        app.settings.matchCase,
        app.settings.wrapAround);

    if (!found.has_value()) {
        if (showNotFoundDialog) {
            ShowNotFoundMessage(app.hMainWnd, app.settings.searchText);
        }
        return false;
    }

    SendMessageW(app.hEdit, EM_SETSEL, static_cast<WPARAM>(found->pos), static_cast<LPARAM>(found->pos + found->len));
    SendMessageW(app.hEdit, EM_SCROLLCARET, 0, 0);
    UpdateStatusBar(app);
    return true;
}

} // namespace nc
