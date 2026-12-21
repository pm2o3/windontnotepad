#pragma once

#include <string>

namespace nc {

struct SystemHookStatus {
    bool isAdmin = false;
    bool classicFilesInstalled = false;
    bool ifeoHookActive = false;
    bool storeNotepadInstalled = false;
    bool startMenuShortcutPresent = false;
    bool contextMenuPresent = false;
    bool backupPresent = false;

    std::wstring installDir;
    std::wstring installedExePath;
    std::wstring storePackageFullName;
    std::wstring storePackageRoot;
};

struct InstallOptions {
    bool removeStoreNotepad = true;
    bool addContextMenu = true;
    bool createStartMenuShortcut = true;
};

bool IsProcessElevated();
std::wstring GetDefaultInstallDir();
std::wstring GetBackupFilePath();

// Strictly read-only inspection (no admin required)
SystemHookStatus InspectSystemStatus();
std::wstring FormatStatusSummary(const SystemHookStatus& status);

// Requires Administrator privileges
bool InstallNotepadClassic(const InstallOptions& opts, std::wstring& outLog);
bool UninstallAndRestoreWin11(std::wstring& outLog, bool& outNeedsStoreDownload);

} // namespace nc
