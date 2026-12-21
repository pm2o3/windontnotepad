#pragma once

#include "app.h"

#include <string>

namespace nc {

std::wstring GetEditText(HWND hEdit);
void SetEditTextClean(AppState& app, const std::wstring& text);

bool CreateOrRecreateEditControl(AppState& app, bool preserveContent);
void ToggleWordWrap(AppState& app);
void AdjustZoom(AppState& app, int deltaPercent);
void ResetZoom(AppState& app);
void ChooseEditorFont(AppState& app);

std::wstring FormatCurrentTimeDate();
void InsertTimeDate(AppState& app);

void GetCaretLineCol(const AppState& app, int& outLine, int& outCol);
int GetLogicalLineCount(const AppState& app);
bool GoToLogicalLine(AppState& app, int targetLineOneBased);

} // namespace nc
