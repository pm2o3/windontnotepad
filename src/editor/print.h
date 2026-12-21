#pragma once

#include "app.h"

#include <string>

namespace nc {

struct HeaderFooterSections {
    std::wstring left;
    std::wstring center;
    std::wstring right;
};

// Formats classic Notepad header/footer codes (&f, &p, &d, &t, &l, &c, &r, &&)
// Pure helper, covered by unit tests.
HeaderFooterSections FormatHeaderFooter(
    const std::wstring& pattern,
    const std::wstring& fileName,
    int pageNumber,
    const std::wstring& dateStr,
    const std::wstring& timeStr);

void ShowPageSetupDialog(AppState& app);
bool PrintDocumentInteractive(AppState& app);
bool PrintDocumentDirect(
    const AppState& app,
    const std::wstring& printerName = L"",
    const std::wstring& driverName = L"",
    const std::wstring& portName = L"");

} // namespace nc
