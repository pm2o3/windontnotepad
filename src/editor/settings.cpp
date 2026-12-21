#include "settings.h"
#include "../common/version.h"

#include <algorithm>

namespace nc {

namespace {

bool ReadRegDword(HKEY hKey, const wchar_t* name, DWORD& outVal) {
    DWORD type = 0;
    DWORD cb = sizeof(DWORD);
    return RegQueryValueExW(hKey, name, nullptr, &type, reinterpret_cast<LPBYTE>(&outVal), &cb) == ERROR_SUCCESS
        && type == REG_DWORD;
}

bool ReadRegString(HKEY hKey, const wchar_t* name, std::wstring& outVal) {
    DWORD type = 0;
    DWORD cb = 0;
    if (RegQueryValueExW(hKey, name, nullptr, &type, nullptr, &cb) != ERROR_SUCCESS || type != REG_SZ) {
        return false;
    }
    if (cb < sizeof(wchar_t)) {
        outVal.clear();
        return true;
    }
    std::wstring buf(cb / sizeof(wchar_t), L'\0');
    if (RegQueryValueExW(hKey, name, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &cb) != ERROR_SUCCESS) {
        return false;
    }
    while (!buf.empty() && buf.back() == L'\0') {
        buf.pop_back();
    }
    outVal = std::move(buf);
    return true;
}

void WriteRegDword(HKEY hKey, const wchar_t* name, DWORD val) {
    RegSetValueExW(hKey, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(DWORD));
}

void WriteRegString(HKEY hKey, const wchar_t* name, const std::wstring& val) {
    DWORD cb = static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t));
    RegSetValueExW(hKey, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()), cb);
}

} // namespace

void LoadSettings(AppSettings& s) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, NC_REG_SETTINGS_KEY, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return;
    }

    DWORD dw = 0;
    std::wstring str;

    if (ReadRegString(hKey, L"lfFaceName", str) && !str.empty()) s.fontFace = str;
    if (ReadRegDword(hKey, L"iPointSize", dw) && dw >= 40 && dw <= 720) s.fontPointTenths = static_cast<int>(dw);
    if (ReadRegDword(hKey, L"lfWeight", dw)) s.fontWeight = static_cast<int>(dw);
    if (ReadRegDword(hKey, L"lfItalic", dw)) s.fontItalic = (dw != 0);
    if (ReadRegDword(hKey, L"lfCharSet", dw)) s.fontCharSet = static_cast<BYTE>(dw);

    if (ReadRegDword(hKey, L"fWrap", dw)) s.wordWrap = (dw != 0);
    if (ReadRegDword(hKey, L"StatusBar", dw)) s.statusBar = (dw != 0);

    if (ReadRegDword(hKey, L"iWindowPosX", dw)) s.windowX = static_cast<int>(dw);
    if (ReadRegDword(hKey, L"iWindowPosY", dw)) s.windowY = static_cast<int>(dw);
    if (ReadRegDword(hKey, L"iWindowPosDX", dw) && dw >= 240) s.windowW = static_cast<int>(dw);
    if (ReadRegDword(hKey, L"iWindowPosDY", dw) && dw >= 180) s.windowH = static_cast<int>(dw);
    if (ReadRegDword(hKey, L"fMaximized", dw)) s.maximized = (dw != 0);

    if (ReadRegDword(hKey, L"fMatchCase", dw)) s.matchCase = (dw != 0);
    if (ReadRegDword(hKey, L"fWrapAround", dw)) s.wrapAround = (dw != 0);
    if (ReadRegString(hKey, L"searchString", str)) s.searchText = str;

    if (ReadRegDword(hKey, L"iMarginLeft", dw)) s.pageSetup.marginLeft = static_cast<int>(dw);
    if (ReadRegDword(hKey, L"iMarginRight", dw)) s.pageSetup.marginRight = static_cast<int>(dw);
    if (ReadRegDword(hKey, L"iMarginTop", dw)) s.pageSetup.marginTop = static_cast<int>(dw);
    if (ReadRegDword(hKey, L"iMarginBottom", dw)) s.pageSetup.marginBottom = static_cast<int>(dw);
    if (ReadRegDword(hKey, L"fLandscape", dw)) s.pageSetup.landscape = (dw != 0);
    if (ReadRegString(hKey, L"szHeader", str)) s.pageSetup.header = str;
    if (ReadRegString(hKey, L"szTrailer", str)) s.pageSetup.footer = str;

    RegCloseKey(hKey);
}

void SaveSettings(const AppState& app) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(
            HKEY_CURRENT_USER,
            NC_REG_SETTINGS_KEY,
            0,
            nullptr,
            REG_OPTION_NON_VOLATILE,
            KEY_WRITE,
            nullptr,
            &hKey,
            nullptr) != ERROR_SUCCESS) {
        return;
    }

    const AppSettings& s = app.settings;
    WriteRegString(hKey, L"lfFaceName", s.fontFace);
    WriteRegDword(hKey, L"iPointSize", static_cast<DWORD>(s.fontPointTenths));
    WriteRegDword(hKey, L"lfWeight", static_cast<DWORD>(s.fontWeight));
    WriteRegDword(hKey, L"lfItalic", s.fontItalic ? 1 : 0);
    WriteRegDword(hKey, L"lfCharSet", static_cast<DWORD>(s.fontCharSet));

    WriteRegDword(hKey, L"fWrap", s.wordWrap ? 1 : 0);
    WriteRegDword(hKey, L"StatusBar", s.statusBar ? 1 : 0);

    if (app.hMainWnd && IsWindow(app.hMainWnd)) {
        WINDOWPLACEMENT wp{};
        wp.length = sizeof(wp);
        if (GetWindowPlacement(app.hMainWnd, &wp)) {
            const RECT& r = wp.rcNormalPosition;
            WriteRegDword(hKey, L"iWindowPosX", static_cast<DWORD>(r.left));
            WriteRegDword(hKey, L"iWindowPosY", static_cast<DWORD>(r.top));
            WriteRegDword(hKey, L"iWindowPosDX", static_cast<DWORD>(r.right - r.left));
            WriteRegDword(hKey, L"iWindowPosDY", static_cast<DWORD>(r.bottom - r.top));
            WriteRegDword(hKey, L"fMaximized", (wp.showCmd == SW_SHOWMAXIMIZED) ? 1 : 0);
        }
    }

    WriteRegDword(hKey, L"fMatchCase", s.matchCase ? 1 : 0);
    WriteRegDword(hKey, L"fWrapAround", s.wrapAround ? 1 : 0);
    WriteRegString(hKey, L"searchString", s.searchText);

    WriteRegDword(hKey, L"iMarginLeft", static_cast<DWORD>(s.pageSetup.marginLeft));
    WriteRegDword(hKey, L"iMarginRight", static_cast<DWORD>(s.pageSetup.marginRight));
    WriteRegDword(hKey, L"iMarginTop", static_cast<DWORD>(s.pageSetup.marginTop));
    WriteRegDword(hKey, L"iMarginBottom", static_cast<DWORD>(s.pageSetup.marginBottom));
    WriteRegDword(hKey, L"fLandscape", s.pageSetup.landscape ? 1 : 0);
    WriteRegString(hKey, L"szHeader", s.pageSetup.header);
    WriteRegString(hKey, L"szTrailer", s.pageSetup.footer);

    RegCloseKey(hKey);
}

void ClampWindowRectToMonitor(int& x, int& y, int& w, int& h) {
    if (x == CW_USEDEFAULT || y == CW_USEDEFAULT) {
        return;
    }
    w = std::max(w, 320);
    h = std::max(h, 240);

    RECT rc{ x, y, x + w, y + h };
    HMONITOR hMon = MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMon, &mi)) {
        return;
    }

    const RECT& wa = mi.rcWork;
    int waW = wa.right - wa.left;
    int waH = wa.bottom - wa.top;
    if (w > waW) w = waW;
    if (h > waH) h = waH;
    if (x < wa.left) x = wa.left;
    if (y < wa.top) y = wa.top;
    if (x + w > wa.right) x = wa.right - w;
    if (y + h > wa.bottom) y = wa.bottom - h;
}

} // namespace nc
