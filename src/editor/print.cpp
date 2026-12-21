#include "print.h"
#include "edit_ops.h"
#include "file_io.h"
#include "resource.h"
#include "../common/version.h"

#include <commdlg.h>
#include <winspool.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <iomanip>
#include <sstream>
#include <vector>

namespace nc {

namespace {

std::wstring FormatInches(int thousandths) {
    std::wostringstream oss;
    oss << std::fixed << std::setprecision(2) << (static_cast<double>(thousandths) / 1000.0);
    return oss.str();
}

int ParseInchesToThousandths(const std::wstring& text, int fallback) {
    try {
        double v = std::stod(text);
        if (v < 0.0) v = 0.0;
        if (v > 5.0) v = 5.0;
        return static_cast<int>(std::lround(v * 1000.0));
    } catch (...) {
        return fallback;
    }
}

std::wstring GetDlgString(HWND hDlg, int id) {
    HWND hCtrl = GetDlgItem(hDlg, id);
    if (!hCtrl) return {};
    int len = GetWindowTextLengthW(hCtrl);
    if (len <= 0) return {};
    std::wstring s(static_cast<size_t>(len), L'\0');
    GetWindowTextW(hCtrl, s.data(), len + 1);
    return s;
}

void GetPrintDateAndTime(std::wstring& outDate, std::wstring& outTime) {
    wchar_t dBuf[64]{};
    wchar_t tBuf[64]{};
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, nullptr, nullptr, dBuf, 64, nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, 0, nullptr, nullptr, tBuf, 64);
    outDate = dBuf;
    outTime = tBuf;
}

// Expands tabs to 8-column stops (classic Notepad printing behavior)
std::wstring ExpandTabs(const std::wstring& line) {
    std::wstring out;
    out.reserve(line.size());
    size_t col = 0;
    for (wchar_t ch : line) {
        if (ch == L'\t') {
            size_t spaces = 8 - (col % 8);
            out.append(spaces, L' ');
            col += spaces;
        } else {
            out.push_back(ch);
            ++col;
        }
    }
    return out;
}

// Wraps logical lines into printer-width lines using GetTextExtentExPointW
std::vector<std::wstring> WrapTextForPrinter(HDC hdc, const std::wstring& text, int maxWidthPx) {
    std::vector<std::wstring> lines;
    if (maxWidthPx <= 0) return lines;

    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find(L'\n', start);
        std::wstring rawLine;
        bool hasMore = (end != std::wstring::npos);
        if (hasMore) {
            size_t lineEnd = end;
            if (lineEnd > start && text[lineEnd - 1] == L'\r') {
                --lineEnd;
            }
            rawLine = text.substr(start, lineEnd - start);
            start = end + 1;
        } else {
            rawLine = text.substr(start);
            start = text.size() + 1;
        }

        std::wstring expanded = ExpandTabs(rawLine);
        if (expanded.empty()) {
            lines.emplace_back();
            continue;
        }

        size_t pos = 0;
        while (pos < expanded.size()) {
            int fit = 0;
            SIZE sz{};
            int rem = static_cast<int>(expanded.size() - pos);
            if (!GetTextExtentExPointW(hdc, expanded.data() + pos, rem, maxWidthPx, &fit, nullptr, &sz) || fit <= 0) {
                fit = 1;
            }
            if (pos + static_cast<size_t>(fit) < expanded.size()) {
                // Prefer breaking on whitespace when wrapping a long line
                size_t breakAt = pos + static_cast<size_t>(fit);
                size_t scan = breakAt;
                while (scan > pos && expanded[scan - 1] != L' ') {
                    --scan;
                }
                if (scan > pos) {
                    fit = static_cast<int>(scan - pos);
                }
            }
            lines.push_back(expanded.substr(pos, static_cast<size_t>(fit)));
            pos += static_cast<size_t>(fit);
        }

        if (!hasMore) break;
    }

    return lines;
}

void DrawHeaderOrFooter(HDC hdc, const HeaderFooterSections& sec, int leftX, int rightX, int y) {
    if (!sec.left.empty()) {
        SetTextAlign(hdc, TA_LEFT | TA_TOP);
        TextOutW(hdc, leftX, y, sec.left.c_str(), static_cast<int>(sec.left.size()));
    }
    if (!sec.center.empty()) {
        SetTextAlign(hdc, TA_CENTER | TA_TOP);
        TextOutW(hdc, (leftX + rightX) / 2, y, sec.center.c_str(), static_cast<int>(sec.center.size()));
    }
    if (!sec.right.empty()) {
        SetTextAlign(hdc, TA_RIGHT | TA_TOP);
        TextOutW(hdc, rightX, y, sec.right.c_str(), static_cast<int>(sec.right.size()));
    }
    SetTextAlign(hdc, TA_LEFT | TA_TOP);
}

bool RenderDocumentToPrinterDC(HDC hdc, const AppState& app, int fromPage, int toPage, bool usePageRange) {
    if (!hdc) return false;

    int dpiX = GetDeviceCaps(hdc, LOGPIXELSX);
    int dpiY = GetDeviceCaps(hdc, LOGPIXELSY);
    int physW = GetDeviceCaps(hdc, PHYSICALWIDTH);
    int physH = GetDeviceCaps(hdc, PHYSICALHEIGHT);
    int offX = GetDeviceCaps(hdc, PHYSICALOFFSETX);
    int offY = GetDeviceCaps(hdc, PHYSICALOFFSETY);
    int horzRes = GetDeviceCaps(hdc, HORZRES);
    int vertRes = GetDeviceCaps(hdc, VERTRES);

    int leftPx = std::max(0, MulDiv(app.settings.pageSetup.marginLeft, dpiX, 1000) - offX);
    int rightPx = std::min(horzRes, physW - MulDiv(app.settings.pageSetup.marginRight, dpiX, 1000) - offX);
    int topPx = std::max(0, MulDiv(app.settings.pageSetup.marginTop, dpiY, 1000) - offY);
    int bottomPx = std::min(vertRes, physH - MulDiv(app.settings.pageSetup.marginBottom, dpiY, 1000) - offY);

    if (rightPx <= leftPx + 50 || bottomPx <= topPx + 50) {
        leftPx = 0;
        rightPx = horzRes;
        topPx = 0;
        bottomPx = vertRes;
    }

    LOGFONTW lf{};
    lf.lfHeight = -MulDiv(app.settings.fontPointTenths, dpiY, 720);
    lf.lfWeight = app.settings.fontWeight;
    lf.lfItalic = app.settings.fontItalic ? TRUE : FALSE;
    lf.lfCharSet = app.settings.fontCharSet;
    wcsncpy_s(lf.lfFaceName, app.settings.fontFace.c_str(), _TRUNCATE);

    HFONT hPrintFont = CreateFontIndirectW(&lf);
    HGDIOBJ hOldFont = hPrintFont ? SelectObject(hdc, hPrintFont) : nullptr;

    TEXTMETRICW tm{};
    GetTextMetricsW(hdc, &tm);
    int lineHeight = std::max(1, static_cast<int>(tm.tmHeight + tm.tmExternalLeading));

    int headerY = topPx;
    int footerY = bottomPx - lineHeight;
    int bodyTop = app.settings.pageSetup.header.empty() ? topPx : (topPx + lineHeight * 2);
    int bodyBottom = app.settings.pageSetup.footer.empty() ? bottomPx : (footerY - lineHeight);
    if (bodyBottom <= bodyTop + lineHeight) {
        bodyTop = topPx;
        bodyBottom = bottomPx;
    }

    int linesPerPage = std::max(1, (bodyBottom - bodyTop) / lineHeight);
    std::wstring text = GetEditText(app.hEdit);
    std::vector<std::wstring> lines = WrapTextForPrinter(hdc, text, rightPx - leftPx);
    if (lines.empty()) {
        lines.emplace_back();
    }

    std::wstring docName = GetDisplayFileName(app.filePath);
    std::wstring dateStr, timeStr;
    GetPrintDateAndTime(dateStr, timeStr);

    DOCINFOW di{};
    di.cbSize = sizeof(di);
    di.lpszDocName = docName.c_str();

    bool ok = false;
    if (StartDocW(hdc, &di) > 0) {
        ok = true;
        int totalPages = static_cast<int>((lines.size() + static_cast<size_t>(linesPerPage) - 1) / static_cast<size_t>(linesPerPage));
        for (int page = 1; page <= totalPages; ++page) {
            if (usePageRange && (page < fromPage || page > toPage)) {
                continue;
            }
            if (StartPage(hdc) <= 0) {
                ok = false;
                break;
            }

            if (hPrintFont) SelectObject(hdc, hPrintFont);
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, RGB(0, 0, 0));

            if (!app.settings.pageSetup.header.empty()) {
                auto hdr = FormatHeaderFooter(app.settings.pageSetup.header, docName, page, dateStr, timeStr);
                DrawHeaderOrFooter(hdc, hdr, leftPx, rightPx, headerY);
            }

            size_t firstLine = static_cast<size_t>(page - 1) * static_cast<size_t>(linesPerPage);
            size_t endLine = std::min(lines.size(), firstLine + static_cast<size_t>(linesPerPage));
            int y = bodyTop;
            for (size_t i = firstLine; i < endLine; ++i) {
                if (!lines[i].empty()) {
                    TextOutW(hdc, leftPx, y, lines[i].c_str(), static_cast<int>(lines[i].size()));
                }
                y += lineHeight;
            }

            if (!app.settings.pageSetup.footer.empty()) {
                auto ftr = FormatHeaderFooter(app.settings.pageSetup.footer, docName, page, dateStr, timeStr);
                DrawHeaderOrFooter(hdc, ftr, leftPx, rightPx, footerY);
            }

            if (EndPage(hdc) <= 0) {
                ok = false;
                break;
            }
        }
        if (ok) {
            EndDoc(hdc);
        } else {
            AbortDoc(hdc);
        }
    }

    if (hOldFont) SelectObject(hdc, hOldFont);
    if (hPrintFont) DeleteObject(hPrintFont);
    return ok;
}

void SetDevModeOrientation(DEVMODEW& dm, bool landscape) {
    dm.dmFields |= DM_ORIENTATION;
    dm.dmOrientation = landscape ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
}

// Loads the default printer's DEVMODE if none has been initialized yet, then applies orientation.
void PrepareDevMode(PageSetupSettings& ps, bool landscape) {
    if (!ps.hDevMode && !ps.hDevNames) {
        PRINTDLGW pd{};
        pd.lStructSize = sizeof(pd);
        pd.Flags = PD_RETURNDEFAULT | PD_NOWARNING;
        if (PrintDlgW(&pd)) {
            ps.hDevMode = pd.hDevMode;
            ps.hDevNames = pd.hDevNames;
        }
    }
    if (ps.hDevMode) {
        if (auto* dm = static_cast<DEVMODEW*>(GlobalLock(ps.hDevMode))) {
            SetDevModeOrientation(*dm, landscape);
            GlobalUnlock(ps.hDevMode);
        }
    }
}

// Builds a validated DEVMODE for the named printer with our orientation applied (empty on failure).
std::vector<BYTE> BuildPrinterDevMode(const std::wstring& printer, bool landscape) {
    std::vector<BYTE> buf;
    std::wstring name = printer;
    HANDLE hPrinter = nullptr;
    if (!OpenPrinterW(name.data(), &hPrinter, nullptr)) {
        return buf;
    }
    LONG cb = DocumentPropertiesW(nullptr, hPrinter, name.data(), nullptr, nullptr, 0);
    if (cb > 0) {
        buf.resize(static_cast<size_t>(cb));
        auto* dm = reinterpret_cast<DEVMODEW*>(buf.data());
        if (DocumentPropertiesW(nullptr, hPrinter, name.data(), dm, nullptr, DM_OUT_BUFFER) == IDOK) {
            SetDevModeOrientation(*dm, landscape);
            // Let the printer driver merge and validate any orientation-dependent fields.
            DocumentPropertiesW(nullptr, hPrinter, name.data(), dm, dm, DM_IN_BUFFER | DM_OUT_BUFFER);
        } else {
            buf.clear();
        }
    }
    ClosePrinter(hPrinter);
    return buf;
}

INT_PTR CALLBACK PageSetupDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* app = reinterpret_cast<AppState*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));

    switch (msg) {
    case WM_INITDIALOG: {
        app = reinterpret_cast<AppState*>(lParam);
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        const auto& ps = app->settings.pageSetup;
        CheckRadioButton(hDlg, IDC_PS_PORTRAIT, IDC_PS_LANDSCAPE, ps.landscape ? IDC_PS_LANDSCAPE : IDC_PS_PORTRAIT);
        SetDlgItemTextW(hDlg, IDC_PS_LEFT, FormatInches(ps.marginLeft).c_str());
        SetDlgItemTextW(hDlg, IDC_PS_RIGHT, FormatInches(ps.marginRight).c_str());
        SetDlgItemTextW(hDlg, IDC_PS_TOP, FormatInches(ps.marginTop).c_str());
        SetDlgItemTextW(hDlg, IDC_PS_BOTTOM, FormatInches(ps.marginBottom).c_str());
        SetDlgItemTextW(hDlg, IDC_PS_HEADER, ps.header.c_str());
        SetDlgItemTextW(hDlg, IDC_PS_FOOTER, ps.footer.c_str());
        return TRUE;
    }

    case WM_COMMAND:
        if (!app) break;
        switch (LOWORD(wParam)) {
        case IDC_PS_PRINTER: {
            PrepareDevMode(app->settings.pageSetup, IsDlgButtonChecked(hDlg, IDC_PS_LANDSCAPE) == BST_CHECKED);
            PAGESETUPDLGW psd{};
            psd.lStructSize = sizeof(psd);
            psd.hwndOwner = hDlg;
            psd.hDevMode = app->settings.pageSetup.hDevMode;
            psd.hDevNames = app->settings.pageSetup.hDevNames;
            psd.Flags = PSD_INTHOUSANDTHSOFINCHES | PSD_MARGINS;
            psd.rtMargin.left = ParseInchesToThousandths(GetDlgString(hDlg, IDC_PS_LEFT), app->settings.pageSetup.marginLeft);
            psd.rtMargin.right = ParseInchesToThousandths(GetDlgString(hDlg, IDC_PS_RIGHT), app->settings.pageSetup.marginRight);
            psd.rtMargin.top = ParseInchesToThousandths(GetDlgString(hDlg, IDC_PS_TOP), app->settings.pageSetup.marginTop);
            psd.rtMargin.bottom = ParseInchesToThousandths(GetDlgString(hDlg, IDC_PS_BOTTOM), app->settings.pageSetup.marginBottom);

            if (PageSetupDlgW(&psd)) {
                app->settings.pageSetup.hDevMode = psd.hDevMode;
                app->settings.pageSetup.hDevNames = psd.hDevNames;
                SetDlgItemTextW(hDlg, IDC_PS_LEFT, FormatInches(psd.rtMargin.left).c_str());
                SetDlgItemTextW(hDlg, IDC_PS_RIGHT, FormatInches(psd.rtMargin.right).c_str());
                SetDlgItemTextW(hDlg, IDC_PS_TOP, FormatInches(psd.rtMargin.top).c_str());
                SetDlgItemTextW(hDlg, IDC_PS_BOTTOM, FormatInches(psd.rtMargin.bottom).c_str());
                if (psd.hDevMode) {
                    if (auto* dm = static_cast<DEVMODEW*>(GlobalLock(psd.hDevMode))) {
                        bool isLand = (dm->dmOrientation == DMORIENT_LANDSCAPE);
                        CheckRadioButton(hDlg, IDC_PS_PORTRAIT, IDC_PS_LANDSCAPE, isLand ? IDC_PS_LANDSCAPE : IDC_PS_PORTRAIT);
                        GlobalUnlock(psd.hDevMode);
                    }
                }
            }
            return TRUE;
        }

        case IDOK: {
            auto& ps = app->settings.pageSetup;
            ps.landscape = (IsDlgButtonChecked(hDlg, IDC_PS_LANDSCAPE) == BST_CHECKED);
            ps.marginLeft = ParseInchesToThousandths(GetDlgString(hDlg, IDC_PS_LEFT), ps.marginLeft);
            ps.marginRight = ParseInchesToThousandths(GetDlgString(hDlg, IDC_PS_RIGHT), ps.marginRight);
            ps.marginTop = ParseInchesToThousandths(GetDlgString(hDlg, IDC_PS_TOP), ps.marginTop);
            ps.marginBottom = ParseInchesToThousandths(GetDlgString(hDlg, IDC_PS_BOTTOM), ps.marginBottom);
            ps.header = GetDlgString(hDlg, IDC_PS_HEADER);
            ps.footer = GetDlgString(hDlg, IDC_PS_FOOTER);
            EndDialog(hDlg, IDOK);
            return TRUE;
        }

        case IDCANCEL:
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

} // namespace

HeaderFooterSections FormatHeaderFooter(
    const std::wstring& pattern,
    const std::wstring& fileName,
    int pageNumber,
    const std::wstring& dateStr,
    const std::wstring& timeStr) {
    HeaderFooterSections out;
    // Classic Notepad defaults to centered text until &l, &c, or &r changes alignment
    std::wstring* target = &out.center;

    for (size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] == L'&' && i + 1 < pattern.size()) {
            wchar_t code = std::towlower(pattern[++i]);
            switch (code) {
            case L'l': target = &out.left; break;
            case L'c': target = &out.center; break;
            case L'r': target = &out.right; break;
            case L'f': target->append(fileName); break;
            case L'p': target->append(std::to_wstring(pageNumber)); break;
            case L'd': target->append(dateStr); break;
            case L't': target->append(timeStr); break;
            case L'&': target->push_back(L'&'); break;
            default:
                target->push_back(L'&');
                target->push_back(pattern[i]);
                break;
            }
        } else {
            target->push_back(pattern[i]);
        }
    }
    return out;
}

void ShowPageSetupDialog(AppState& app) {
    DialogBoxParamW(
        app.hInstance,
        MAKEINTRESOURCEW(IDD_PAGESETUP),
        app.hMainWnd,
        PageSetupDlgProc,
        reinterpret_cast<LPARAM>(&app));
}

bool PrintDocumentInteractive(AppState& app) {
    PrepareDevMode(app.settings.pageSetup, app.settings.pageSetup.landscape);

    PRINTDLGW pd{};
    pd.lStructSize = sizeof(pd);
    pd.hwndOwner = app.hMainWnd;
    pd.hDevMode = app.settings.pageSetup.hDevMode;
    pd.hDevNames = app.settings.pageSetup.hDevNames;
    pd.Flags = PD_RETURNDC | PD_NOSELECTION | PD_USEDEVMODECOPIESANDCOLLATE;
    pd.nFromPage = 1;
    pd.nToPage = 1;
    pd.nMinPage = 1;
    pd.nMaxPage = 9999;

    if (!PrintDlgW(&pd)) {
        return false;
    }

    app.settings.pageSetup.hDevMode = pd.hDevMode;
    app.settings.pageSetup.hDevNames = pd.hDevNames;
    // Keep Page Setup in sync if the user changed orientation inside the Print dialog.
    if (pd.hDevMode) {
        if (auto* dm = static_cast<DEVMODEW*>(GlobalLock(pd.hDevMode))) {
            app.settings.pageSetup.landscape = (dm->dmOrientation == DMORIENT_LANDSCAPE);
            GlobalUnlock(pd.hDevMode);
        }
    }

    bool useRange = (pd.Flags & PD_PAGENUMS) != 0;
    bool ok = RenderDocumentToPrinterDC(pd.hDC, app, pd.nFromPage, pd.nToPage, useRange);
    DeleteDC(pd.hDC);
    return ok;
}

bool PrintDocumentDirect(
    const AppState& app,
    const std::wstring& printerName,
    const std::wstring& driverName,
    const std::wstring& portName) {
    std::wstring targetPrinter = printerName;
    if (targetPrinter.empty()) {
        DWORD needed = 0;
        GetDefaultPrinterW(nullptr, &needed);
        if (needed > 0) {
            targetPrinter.resize(needed);
            if (GetDefaultPrinterW(targetPrinter.data(), &needed)) {
                while (!targetPrinter.empty() && targetPrinter.back() == L'\0') {
                    targetPrinter.pop_back();
                }
            } else {
                targetPrinter.clear();
            }
        }
    }
    if (targetPrinter.empty()) {
        return false;
    }

    std::vector<BYTE> devMode = BuildPrinterDevMode(targetPrinter, app.settings.pageSetup.landscape);
    HDC hdc = CreateDCW(
        driverName.empty() ? L"WINSPOOL" : driverName.c_str(),
        targetPrinter.c_str(),
        portName.empty() ? nullptr : portName.c_str(),
        devMode.empty() ? nullptr : reinterpret_cast<const DEVMODEW*>(devMode.data()));
    if (!hdc) {
        return false;
    }

    bool ok = RenderDocumentToPrinterDC(hdc, app, 1, 9999, false);
    DeleteDC(hdc);
    return ok;
}

} // namespace nc
