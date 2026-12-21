#pragma once

#include "app.h"
#include "../common/cmdline.h"

#include <optional>
#include <string>

namespace nc {

std::wstring GetDisplayFileName(const std::wstring& fullPath);

// Prompts "Do you want to save changes to ...?" if modified.
// Returns true if it is safe to proceed (saved or user chose Don't Save), false if cancelled.
bool ConfirmSaveIfModified(AppState& app);

bool LoadFileIntoEditor(
    AppState& app,
    const std::wstring& path,
    ForcedEncoding forced = ForcedEncoding::Auto,
    bool interactiveCreatePrompt = false,
    std::optional<TextEncoding> explicitEncoding = std::nullopt);
bool SaveCurrentFile(AppState& app);
bool SaveFileAs(AppState& app);
bool OpenFileDialogAndLoad(AppState& app);
void NewDocument(AppState& app);
void LaunchNewWindow();

// Pure helpers (also covered by unit tests)
bool ShouldAppendDotLogTimestamp(const std::wstring& editText);

} // namespace nc
