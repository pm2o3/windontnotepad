#pragma once

#include "app.h"

#include <optional>
#include <string>

namespace nc {

struct SearchResult {
    size_t pos = 0;
    size_t len = 0;
};

// Pure search & replace helpers (unit-tested)
std::optional<SearchResult> FindTextInString(
    const std::wstring& haystack,
    const std::wstring& needle,
    size_t selStart,
    size_t selEnd,
    bool searchDown,
    bool matchCase,
    bool wrapAround);

size_t ReplaceAllInString(
    std::wstring& text,
    const std::wstring& needle,
    const std::wstring& replacement,
    bool matchCase);

// Dialog & command entry points
void ShowFindDialog(AppState& app);
void ShowReplaceDialog(AppState& app);
void ShowGoToDialog(AppState& app);
bool ExecuteFindNext(AppState& app, bool searchDown, bool showNotFoundDialog = true);

} // namespace nc
