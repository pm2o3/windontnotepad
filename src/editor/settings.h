#pragma once

#include "app.h"

namespace nc {

void LoadSettings(AppSettings& settings);
void SaveSettings(const AppState& app);

// Ensures a saved window rect is visible on at least one currently connected monitor.
void ClampWindowRectToMonitor(int& x, int& y, int& w, int& h);

} // namespace nc
