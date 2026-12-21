#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "encoding.h"

#include <string>

namespace nc {

struct PageSetupSettings {
    int marginLeft = 750;   // thousandths of an inch (0.75")
    int marginRight = 750;
    int marginTop = 1000;   // 1.00"
    int marginBottom = 1000;
    bool landscape = false;
    std::wstring header = L"&f";
    std::wstring footer = L"Page &p";
    HGLOBAL hDevMode = nullptr;
    HGLOBAL hDevNames = nullptr;
};

struct AppSettings {
    std::wstring fontFace = L"Consolas";
    int fontPointTenths = 110; // 11.0 pt
    int fontWeight = FW_NORMAL;
    bool fontItalic = false;
    BYTE fontCharSet = DEFAULT_CHARSET;

    bool wordWrap = false;
    bool statusBar = true;

    int windowX = CW_USEDEFAULT;
    int windowY = CW_USEDEFAULT;
    int windowW = 860;
    int windowH = 600;
    bool maximized = false;

    std::wstring searchText;
    std::wstring replaceText;
    bool matchCase = false;
    bool wrapAround = true;
    bool searchDown = true;

    PageSetupSettings pageSetup;
};

struct AppState {
    HINSTANCE hInstance = nullptr;
    HWND hMainWnd = nullptr;
    HWND hEdit = nullptr;
    HWND hStatus = nullptr;
    HWND hFindDlg = nullptr;
    HWND hReplaceDlg = nullptr;
    HFONT hFont = nullptr;
    UINT dpi = 96;

    // Document state
    std::wstring filePath;
    TextEncoding encoding = TextEncoding::Utf8;
    LineEnding lineEnding = LineEnding::CrLf;
    bool modified = false;
    int zoomPercent = 100; // 10..500 in 10% increments

    AppSettings settings;
};

// Implemented across editor modules:
void UpdateWindowTitle(AppState& app);
void UpdateStatusBar(AppState& app);
void LayoutChildren(AppState& app);
void ApplyFont(AppState& app);

} // namespace nc
