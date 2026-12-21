#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include "hooks.h"
#include "setup_resource.h"
#include "../common/version.h"

#include <algorithm>
#include <cwctype>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace nc {

namespace {

constexpr wchar_t kIfeoBaseKey[] = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\notepad.exe";
constexpr wchar_t kAppPathsHklmKey[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\notepad.exe";
constexpr wchar_t kAppPathsHkcuKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\notepad.exe";
constexpr wchar_t kProgIdText[] = L"NotepadClassic.TextFile";
constexpr wchar_t kContextMenuKey[] = L"SOFTWARE\\Classes\\*\\shell\\NotepadClassicEdit";
constexpr wchar_t kAppsClassKey[] = L"SOFTWARE\\Classes\\Applications\\NotepadClassic.exe";
constexpr wchar_t kCapabilitiesKey[] = L"SOFTWARE\\NotepadClassic\\Capabilities";
constexpr wchar_t kRegAppsKey[] = L"SOFTWARE\\RegisteredApplications";
constexpr wchar_t kTxtFileLegacyKey[] = L"SOFTWARE\\Classes\\txtfilelegacy";
constexpr wchar_t kTxtShellNewKey[] = L"SOFTWARE\\Classes\\.txt\\ShellNew";

const wchar_t* const kManagedExtensions[] = { L".txt", L".log", L".ini", L".inf", L".scp", L".wtx" };
const wchar_t* const kExtraDefaultExtensions[] = { L".log", L".ini", L".inf", L".scp", L".wtx" };

void AppendLog(std::wstring& log, const std::wstring& line) {
    if (!log.empty()) log += L"\r\n";
    log += line;
}

bool ContainsIgnoreCase(const std::wstring& haystack, const std::wstring& needle) {
    if (needle.empty()) return true;
    auto it = std::search(
        haystack.begin(), haystack.end(),
        needle.begin(), needle.end(),
        [](wchar_t a, wchar_t b) { return std::towlower(a) == std::towlower(b); });
    return it != haystack.end();
}

bool PathExists(const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring GetKnownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    if (FAILED(SHGetKnownFolderPath(id, 0, nullptr, &p)) || !p) {
        return {};
    }
    std::wstring res = p;
    CoTaskMemFree(p);
    return res;
}

std::wstring GetWindowsDir() {
    wchar_t buf[MAX_PATH]{};
    UINT n = GetWindowsDirectoryW(buf, MAX_PATH);
    return (n > 0 && n < MAX_PATH) ? std::wstring(buf, n) : std::wstring(L"C:\\Windows");
}

std::wstring GetStartMenuShortcutPath() {
    std::wstring programs = GetKnownFolder(FOLDERID_CommonPrograms);
    if (programs.empty()) return {};
    return programs + L"\\Notepad.lnk";
}

bool RegKeyExists(HKEY root, const wchar_t* subkey) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ | KEY_WOW64_64KEY, &hKey) == ERROR_SUCCESS) {
        RegCloseKey(hKey);
        return true;
    }
    return false;
}

bool ReadRegSz(HKEY root, const wchar_t* subkey, const wchar_t* valName, std::wstring& out, DWORD* outType = nullptr) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0, cb = 0;
    LSTATUS st = RegQueryValueExW(hKey, valName, nullptr, &type, nullptr, &cb);
    if (st != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) {
        RegCloseKey(hKey);
        return false;
    }
    if (outType) *outType = type;
    if (cb < sizeof(wchar_t)) {
        out.clear();
        RegCloseKey(hKey);
        return true;
    }
    std::wstring buf(cb / sizeof(wchar_t), L'\0');
    st = RegQueryValueExW(hKey, valName, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &cb);
    RegCloseKey(hKey);
    if (st != ERROR_SUCCESS) return false;
    while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
    out = std::move(buf);
    return true;
}

bool ReadRegDword(HKEY root, const wchar_t* subkey, const wchar_t* valName, DWORD& out) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0, cb = sizeof(DWORD);
    LSTATUS st = RegQueryValueExW(hKey, valName, nullptr, &type, reinterpret_cast<LPBYTE>(&out), &cb);
    RegCloseKey(hKey);
    return st == ERROR_SUCCESS && type == REG_DWORD;
}

bool WriteRegSz(HKEY root, const wchar_t* subkey, const wchar_t* valName, const std::wstring& val, DWORD type = REG_SZ) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    DWORD cb = static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t));
    LSTATUS st = RegSetValueExW(hKey, valName, 0, type, reinterpret_cast<const BYTE*>(val.c_str()), cb);
    RegCloseKey(hKey);
    return st == ERROR_SUCCESS;
}

bool WriteRegDword(HKEY root, const wchar_t* subkey, const wchar_t* valName, DWORD val) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    LSTATUS st = RegSetValueExW(hKey, valName, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(DWORD));
    RegCloseKey(hKey);
    return st == ERROR_SUCCESS;
}

void DeleteRegVal(HKEY root, const wchar_t* subkey, const wchar_t* valName) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_WRITE | KEY_WOW64_64KEY, &hKey) == ERROR_SUCCESS) {
        RegDeleteValueW(hKey, valName);
        RegCloseKey(hKey);
    }
}

void DeleteRegTree(HKEY root, const wchar_t* subkey) {
    RegDeleteTreeW(root, subkey);
}

bool FindStoreNotepadInRegistry(std::wstring& outFullName, std::wstring& outRootFolder) {
    outFullName.clear();
    outRootFolder.clear();
    const wchar_t* repoKey = L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\Repository\\Packages";
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, repoKey, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }

    wchar_t nameBuf[256]{};
    DWORD idx = 0;
    while (true) {
        DWORD nameLen = ARRAYSIZE(nameBuf);
        LSTATUS st = RegEnumKeyExW(hKey, idx++, nameBuf, &nameLen, nullptr, nullptr, nullptr, nullptr);
        if (st == ERROR_NO_MORE_ITEMS) break;
        if (st != ERROR_SUCCESS) continue;

        std::wstring keyName(nameBuf, nameLen);
        if (keyName.rfind(L"Microsoft.WindowsNotepad_", 0) == 0) {
            outFullName = keyName;
            std::wstring fullSub = std::wstring(repoKey) + L"\\" + keyName;
            ReadRegSz(HKEY_CURRENT_USER, fullSub.c_str(), L"PackageRootFolder", outRootFolder);
            RegCloseKey(hKey);
            return true;
        }
    }
    RegCloseKey(hKey);
    return false;
}

bool RunHiddenProcess(const std::wstring& cmdLine, DWORD& outExitCode, std::wstring& outOutput, DWORD timeoutMs = 120000) {
    outExitCode = 1;
    outOutput.clear();

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hReadPipe = nullptr, hWritePipe = nullptr;
    if (!CreatePipe(&hReadPipe, &hWritePipe, &sa, 0)) {
        return false;
    }
    SetHandleInformation(hReadPipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = hWritePipe;
    si.hStdError = hWritePipe;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = cmdLine;
    BOOL ok = CreateProcessW(
        nullptr,
        mutableCmd.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi);

    CloseHandle(hWritePipe);
    if (!ok) {
        CloseHandle(hReadPipe);
        return false;
    }

    std::string rawOut;
    char buf[4096];
    DWORD bytesRead = 0;
    while (ReadFile(hReadPipe, buf, sizeof(buf), &bytesRead, nullptr) && bytesRead > 0) {
        rawOut.append(buf, bytesRead);
    }
    CloseHandle(hReadPipe);

    WaitForSingleObject(pi.hProcess, timeoutMs);
    GetExitCodeProcess(pi.hProcess, &outExitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (!rawOut.empty()) {
        int needed = MultiByteToWideChar(CP_UTF8, 0, rawOut.data(), static_cast<int>(rawOut.size()), nullptr, 0);
        if (needed > 0) {
            outOutput.resize(static_cast<size_t>(needed));
            MultiByteToWideChar(CP_UTF8, 0, rawOut.data(), static_cast<int>(rawOut.size()), outOutput.data(), needed);
        }
    }
    return true;
}

bool ExtractEditorBinary(const std::wstring& destExePath, std::wstring& log) {
    HRSRC hRes = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_EDITOR_PAYLOAD), RT_RCDATA);
    if (hRes) {
        HGLOBAL hLoaded = LoadResource(nullptr, hRes);
        DWORD resSize = SizeofResource(nullptr, hRes);
        if (hLoaded && resSize > 0) {
            const void* data = LockResource(hLoaded);
            if (data) {
                HANDLE hFile = CreateFileW(
                    destExePath.c_str(),
                    GENERIC_WRITE,
                    0,
                    nullptr,
                    CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL,
                    nullptr);
                if (hFile == INVALID_HANDLE_VALUE) {
                    DWORD err = GetLastError();
                    if (err == ERROR_SHARING_VIOLATION) {
                        AppendLog(log, L"ERROR: NotepadClassic.exe is currently running. Please close open Notepad Classic windows and try again.");
                    } else {
                        AppendLog(log, L"ERROR: Could not write " + destExePath + L" (error " + std::to_wstring(err) + L").");
                    }
                    return false;
                }
                DWORD written = 0;
                BOOL ok = WriteFile(hFile, data, resSize, &written, nullptr);
                CloseHandle(hFile);
                if (ok && written == resSize) {
                    AppendLog(log, L"[OK] Installed NotepadClassic.exe (" + std::to_wstring(resSize / 1024) + L" KB) to " + destExePath);
                    return true;
                }
                AppendLog(log, L"ERROR: Incomplete write to " + destExePath);
                return false;
            }
        }
    }

    // Fallback: look for NotepadClassic.exe next to the setup executable
    wchar_t selfPath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
    std::wstring dir = selfPath;
    size_t slash = dir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        std::wstring sibling = dir.substr(0, slash + 1) + NC_EDITOR_EXE_NAME;
        if (PathExists(sibling)) {
            if (CopyFileW(sibling.c_str(), destExePath.c_str(), FALSE)) {
                AppendLog(log, L"[OK] Copied NotepadClassic.exe from " + sibling);
                return true;
            }
        }
    }

    AppendLog(log, L"ERROR: Could not locate NotepadClassic.exe payload.");
    return false;
}

bool CopySelfToInstallDir(const std::wstring& destSetupPath, std::wstring& log) {
    wchar_t selfPath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
    if (_wcsicmp(selfPath, destSetupPath.c_str()) == 0) {
        return true;
    }
    if (CopyFileW(selfPath, destSetupPath.c_str(), FALSE)) {
        AppendLog(log, L"[OK] Copied setup/uninstaller to " + destSetupPath);
        return true;
    }
    AppendLog(log, L"[WARN] Could not copy uninstaller to " + destSetupPath + L" (non-fatal).");
    return false;
}

bool CreateShortcutLnk(const std::wstring& lnkPath, const std::wstring& targetExe, const std::wstring& desc) {
    ComPtr<IShellLinkW> sl;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl)))) {
        return false;
    }
    sl->SetPath(targetExe.c_str());
    sl->SetDescription(desc.c_str());
    sl->SetIconLocation(targetExe.c_str(), 0);

    size_t slash = targetExe.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        std::wstring workDir = targetExe.substr(0, slash);
        sl->SetWorkingDirectory(workDir.c_str());
    }

    ComPtr<IPersistFile> pf;
    if (FAILED(sl.As(&pf))) {
        return false;
    }
    return SUCCEEDED(pf->Save(lnkPath.c_str(), TRUE));
}

void WriteIniStr(const std::wstring& file, const wchar_t* sec, const wchar_t* key, const std::wstring& val) {
    // GetPrivateProfileStringW strips one matching pair of outer quotes on read; wrapping every
    // value preserves quoted command lines (e.g. "C:\Program Files\app.exe" "%1") losslessly.
    WritePrivateProfileStringW(sec, key, (L"\"" + val + L"\"").c_str(), file.c_str());
}

std::wstring ReadIniStr(const std::wstring& file, const wchar_t* sec, const wchar_t* key, const wchar_t* def = L"") {
    wchar_t buf[1024]{};
    GetPrivateProfileStringW(sec, key, def, buf, ARRAYSIZE(buf), file.c_str());
    return buf;
}

// Records an HKLM string value's presence, data, and type (REG_SZ / REG_EXPAND_SZ).
// Values already pointing to NotepadClassic.exe are treated as absent so uninstall never
// restores references to an executable it is deleting.
bool BackupRegValue(const std::wstring& file, const wchar_t* sec, const std::wstring& name, const std::wstring& subkey, const wchar_t* valName) {
    std::wstring val;
    DWORD type = REG_SZ;
    bool had = ReadRegSz(HKEY_LOCAL_MACHINE, subkey.c_str(), valName, val, &type)
        && !ContainsIgnoreCase(val, NC_EDITOR_EXE_NAME);
    WriteIniStr(file, sec, (L"Had" + name).c_str(), had ? L"1" : L"0");
    if (had) {
        WriteIniStr(file, sec, name.c_str(), val);
        WriteIniStr(file, sec, (name + L"Type").c_str(), std::to_wstring(type));
    }
    return had;
}

void RestoreRegValue(const std::wstring& file, const wchar_t* sec, const std::wstring& name, const std::wstring& subkey, const wchar_t* valName) {
    if (ReadIniStr(file, sec, (L"Had" + name).c_str(), L"0") != L"1") {
        DeleteRegVal(HKEY_LOCAL_MACHINE, subkey.c_str(), valName);
        return;
    }
    std::wstring val = ReadIniStr(file, sec, name.c_str());
    std::wstring typeStr = ReadIniStr(file, sec, (name + L"Type").c_str());
    // Backward compatibility: v1.0.0 backups did not record the registry value type.
    DWORD regType = typeStr.empty()
        ? (val.find(L'%') != std::wstring::npos ? REG_EXPAND_SZ : REG_SZ)
        : static_cast<DWORD>(_wtoi(typeStr.c_str()));
    WriteRegSz(HKEY_LOCAL_MACHINE, subkey.c_str(), valName, val, regType);
}

struct LegacyVerb {
    const wchar_t* verb;
    const wchar_t* hadKey;
    const wchar_t* commandKey;
    const wchar_t* inboxFallback; // Used only when restoring from a v1.0.0 backup without saved command text
};

const LegacyVerb kLegacyVerbs[] = {
    { L"open",  L"HadOpen",  L"OpenCommand",  L"%SystemRoot%\\system32\\NOTEPAD.EXE %1" },
    { L"edit",  L"HadEdit",  L"EditCommand",  L"%SystemRoot%\\system32\\NOTEPAD.EXE %1" },
    { L"print", L"HadPrint", L"PrintCommand", L"%SystemRoot%\\system32\\NOTEPAD.EXE /p %1" },
};

void SavePreInstallBackupIfMissing(const SystemHookStatus& preStatus, bool willRemoveStore, std::wstring& log) {
    std::wstring backupFile = GetBackupFilePath();
    if (PathExists(backupFile)) {
        AppendLog(log, L"[OK] Preserving existing pre-install backup at " + backupFile);
        return;
    }

    size_t slash = backupFile.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        SHCreateDirectoryExW(nullptr, backupFile.substr(0, slash).c_str(), nullptr);
    }

    WriteIniStr(backupFile, L"Backup", L"Version", NC_VERSION_STRING_W);
    WriteIniStr(backupFile, L"Store", L"WasInstalled", preStatus.storeNotepadInstalled ? L"1" : L"0");
    WriteIniStr(backupFile, L"Store", L"RemovedByUs", (preStatus.storeNotepadInstalled && willRemoveStore) ? L"1" : L"0");
    WriteIniStr(backupFile, L"Store", L"PackageFullName", preStatus.storePackageFullName);
    WriteIniStr(backupFile, L"Store", L"PackageRoot", preStatus.storePackageRoot);

    DWORD useFilter = 0;
    bool hadUseFilter = ReadRegDword(HKEY_LOCAL_MACHINE, kIfeoBaseKey, L"UseFilter", useFilter);
    WriteIniStr(backupFile, L"IFEO", L"HadUseFilter", hadUseFilter ? L"1" : L"0");
    WriteIniStr(backupFile, L"IFEO", L"UseFilter", std::to_wstring(useFilter));

    for (int i = 0; i < 3; ++i) {
        std::wstring sub = std::wstring(kIfeoBaseKey) + L"\\" + std::to_wstring(i);
        std::wstring sec = L"IFEO_" + std::to_wstring(i);
        bool exists = RegKeyExists(HKEY_LOCAL_MACHINE, sub.c_str());
        WriteIniStr(backupFile, sec.c_str(), L"Existed", exists ? L"1" : L"0");
        if (exists) {
            std::wstring s;
            DWORD dw = 0;
            if (ReadRegSz(HKEY_LOCAL_MACHINE, sub.c_str(), L"FilterFullPath", s))
                WriteIniStr(backupFile, sec.c_str(), L"FilterFullPath", s);
            if (ReadRegSz(HKEY_LOCAL_MACHINE, sub.c_str(), L"Debugger", s) && ContainsIgnoreCase(s, NC_EDITOR_EXE_NAME)) {
                // Already hooked by us while the original backup is missing: record Windows 11 defaults.
                WriteIniStr(backupFile, sec.c_str(), L"HadAliasRedirect", L"1");
                continue;
            }
            if (ReadRegDword(HKEY_LOCAL_MACHINE, sub.c_str(), L"AppExecutionAliasRedirect", dw)) {
                WriteIniStr(backupFile, sec.c_str(), L"HadAliasRedirect", L"1");
                WriteIniStr(backupFile, sec.c_str(), L"AliasRedirect", std::to_wstring(dw));
            }
            if (ReadRegSz(HKEY_LOCAL_MACHINE, sub.c_str(), L"AppExecutionAliasRedirectPackages", s))
                WriteIniStr(backupFile, sec.c_str(), L"AliasRedirectPackages", s);
            if (ReadRegSz(HKEY_LOCAL_MACHINE, sub.c_str(), L"Debugger", s))
                WriteIniStr(backupFile, sec.c_str(), L"Debugger", s);
        }
    }

    BackupRegValue(backupFile, L"Registry", L"AppPath", kAppPathsHklmKey, nullptr);
    BackupRegValue(backupFile, L"Registry", L"AppPathDir", kAppPathsHklmKey, L"Path");
    WriteIniStr(backupFile, L"Registry", L"TxtShellNewExisted", RegKeyExists(HKEY_LOCAL_MACHINE, kTxtShellNewKey) ? L"1" : L"0");

    const std::wstring legacyKey = kTxtFileLegacyKey;
    BackupRegValue(backupFile, L"TxtLegacy", L"Default", legacyKey, nullptr);
    BackupRegValue(backupFile, L"TxtLegacy", L"DefaultIcon", legacyKey + L"\\DefaultIcon", nullptr);
    for (const LegacyVerb& v : kLegacyVerbs) {
        std::wstring cmdSubkey = legacyKey + L"\\shell\\" + v.verb + L"\\command";
        bool hadCmd = BackupRegValue(backupFile, L"TxtLegacy", v.commandKey, cmdSubkey, nullptr);
        WriteIniStr(backupFile, L"TxtLegacy", v.hadKey, hadCmd ? L"1" : L"0");
    }

    for (const wchar_t* ext : kExtraDefaultExtensions) {
        std::wstring extKey = std::wstring(L"SOFTWARE\\Classes\\") + ext;
        std::wstring curDef;
        bool had = ReadRegSz(HKEY_LOCAL_MACHINE, extKey.c_str(), nullptr, curDef) && !curDef.empty();
        WriteIniStr(backupFile, L"ExtDefaults", ext, had ? curDef : L"");
    }

    AppendLog(log, L"[OK] Saved Windows 11 pre-install backup to " + backupFile);
}

} // namespace

bool IsProcessElevated() {
    BOOL elevated = FALSE;
    HANDLE hToken = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        TOKEN_ELEVATION te{};
        DWORD cb = sizeof(te);
        if (GetTokenInformation(hToken, TokenElevation, &te, sizeof(te), &cb)) {
            elevated = te.TokenIsElevated != 0;
        }
        CloseHandle(hToken);
    }
    return elevated != FALSE;
}

std::wstring GetDefaultInstallDir() {
    std::wstring pf = GetKnownFolder(FOLDERID_ProgramFiles);
    if (pf.empty()) pf = L"C:\\Program Files";
    return pf + L"\\" + NC_INSTALL_SUBDIR;
}

std::wstring GetBackupFilePath() {
    std::wstring pd = GetKnownFolder(FOLDERID_ProgramData);
    if (pd.empty()) pd = L"C:\\ProgramData";
    return pd + L"\\" + NC_BACKUP_DIR_NAME + L"\\" + NC_BACKUP_FILE_NAME;
}

SystemHookStatus InspectSystemStatus() {
    SystemHookStatus s;
    s.isAdmin = IsProcessElevated();
    s.installDir = GetDefaultInstallDir();
    s.installedExePath = s.installDir + L"\\" + NC_EDITOR_EXE_NAME;
    s.classicFilesInstalled = PathExists(s.installedExePath);
    s.backupPresent = PathExists(GetBackupFilePath());
    s.storeNotepadInstalled = FindStoreNotepadInRegistry(s.storePackageFullName, s.storePackageRoot);

    for (int i = 0; i < 3; ++i) {
        std::wstring sub = std::wstring(kIfeoBaseKey) + L"\\" + std::to_wstring(i);
        std::wstring dbg;
        if (ReadRegSz(HKEY_LOCAL_MACHINE, sub.c_str(), L"Debugger", dbg) && ContainsIgnoreCase(dbg, NC_EDITOR_EXE_NAME)) {
            s.ifeoHookActive = true;
            break;
        }
    }

    std::wstring lnk = GetStartMenuShortcutPath();
    s.startMenuShortcutPresent = !lnk.empty() && PathExists(lnk);
    s.contextMenuPresent = RegKeyExists(HKEY_LOCAL_MACHINE, kContextMenuKey);
    return s;
}

std::wstring FormatStatusSummary(const SystemHookStatus& s) {
    std::wstring out;
    out += L"Classic Notepad installed: ";
    out += s.classicFilesInstalled ? L"Yes" : L"No";
    out += L"    |    notepad.exe hook: ";
    out += s.ifeoHookActive ? L"Active" : L"Windows Default";
    out += L"\r\nWindows 11 Store Notepad: ";
    out += s.storeNotepadInstalled ? L"Installed (active)" : L"Removed (Classic active)";
    out += L"\r\nStart Menu shortcut: ";
    out += s.startMenuShortcutPresent ? L"Present" : L"Not created";
    out += L"    |    Context menu: ";
    out += s.contextMenuPresent ? L"Enabled" : L"Not enabled";
    return out;
}

bool InstallNotepadClassic(const InstallOptions& opts, std::wstring& log) {
    log.clear();
    if (!IsProcessElevated()) {
        AppendLog(log, L"ERROR: Administrator privileges are required to install Windows hooks.");
        return false;
    }

    SystemHookStatus pre = InspectSystemStatus();

    // 1. Create install directory and write binaries
    std::wstring installDir = GetDefaultInstallDir();
    SHCreateDirectoryExW(nullptr, installDir.c_str(), nullptr);
    std::wstring exePath = installDir + L"\\" + NC_EDITOR_EXE_NAME;
    std::wstring setupCopyPath = installDir + L"\\" + NC_SETUP_EXE_NAME;

    if (!ExtractEditorBinary(exePath, log)) {
        return false;
    }
    CopySelfToInstallDir(setupCopyPath, log);

    // 2. Save backup snapshot before changing any Windows hooks
    SavePreInstallBackupIfMissing(pre, opts.removeStoreNotepad, log);

    // 3. Configure IFEO notepad.exe redirect for System32, SysWOW64, Windows
    std::wstring winDir = GetWindowsDir();
    const std::wstring targets[3] = {
        winDir + L"\\System32\\notepad.exe",
        winDir + L"\\SysWOW64\\notepad.exe",
        winDir + L"\\notepad.exe",
    };
    std::wstring debuggerCmd = L"\"" + exePath + L"\" --ifeo";

    bool ifeoOk = WriteRegDword(HKEY_LOCAL_MACHINE, kIfeoBaseKey, L"UseFilter", 1);
    for (int i = 0; i < 3; ++i) {
        std::wstring sub = std::wstring(kIfeoBaseKey) + L"\\" + std::to_wstring(i);
        DeleteRegVal(HKEY_LOCAL_MACHINE, sub.c_str(), L"AppExecutionAliasRedirect");
        DeleteRegVal(HKEY_LOCAL_MACHINE, sub.c_str(), L"AppExecutionAliasRedirectPackages");
        ifeoOk = WriteRegSz(HKEY_LOCAL_MACHINE, sub.c_str(), L"FilterFullPath", targets[i]) && ifeoOk;
        ifeoOk = WriteRegSz(HKEY_LOCAL_MACHINE, sub.c_str(), L"Debugger", debuggerCmd) && ifeoOk;
    }
    if (!ifeoOk) {
        AppendLog(log, L"ERROR: Failed to configure Image File Execution Options for notepad.exe.");
        return false;
    }
    AppendLog(log, L"[OK] Hooked notepad.exe (System32, SysWOW64, Windows) via IFEO.");

    // Register App Paths for Win+R -> notepad
    WriteRegSz(HKEY_LOCAL_MACHINE, kAppPathsHklmKey, nullptr, exePath);
    WriteRegSz(HKEY_LOCAL_MACHINE, kAppPathsHklmKey, L"Path", installDir);
    AppendLog(log, L"[OK] Registered HKLM App Paths for notepad.exe.");

    // 4. Register ProgID, Default Apps Capabilities, txtfilelegacy, and New -> Text Document
    std::wstring openCmd = L"\"" + exePath + L"\" \"%1\"";
    std::wstring printCmd = L"\"" + exePath + L"\" /p \"%1\"";
    std::wstring printToCmd = L"\"" + exePath + L"\" /pt \"%1\" \"%2\" \"%3\" \"%4\"";
    std::wstring iconPath = L"\"" + exePath + L"\",0";
    std::wstring txtDocIcon = L"%SystemRoot%\\system32\\imageres.dll,-102";

    std::wstring progKey = std::wstring(L"SOFTWARE\\Classes\\") + kProgIdText;
    WriteRegSz(HKEY_LOCAL_MACHINE, progKey.c_str(), nullptr, L"Text Document");
    WriteRegSz(HKEY_LOCAL_MACHINE, (progKey + L"\\DefaultIcon").c_str(), nullptr, txtDocIcon, REG_EXPAND_SZ);
    WriteRegSz(HKEY_LOCAL_MACHINE, (progKey + L"\\shell\\open\\command").c_str(), nullptr, openCmd);
    WriteRegSz(HKEY_LOCAL_MACHINE, (progKey + L"\\shell\\edit\\command").c_str(), nullptr, openCmd);
    WriteRegSz(HKEY_LOCAL_MACHINE, (progKey + L"\\shell\\print\\command").c_str(), nullptr, printCmd);
    WriteRegSz(HKEY_LOCAL_MACHINE, (progKey + L"\\shell\\printto\\command").c_str(), nullptr, printToCmd);

    // Applications\NotepadClassic.exe
    WriteRegSz(HKEY_LOCAL_MACHINE, kAppsClassKey, L"FriendlyAppName", L"Notepad");
    WriteRegSz(HKEY_LOCAL_MACHINE, (std::wstring(kAppsClassKey) + L"\\DefaultIcon").c_str(), nullptr, iconPath);
    WriteRegSz(HKEY_LOCAL_MACHINE, (std::wstring(kAppsClassKey) + L"\\shell\\open\\command").c_str(), nullptr, openCmd);
    WriteRegSz(HKEY_LOCAL_MACHINE, (std::wstring(kAppsClassKey) + L"\\shell\\edit\\command").c_str(), nullptr, openCmd);

    // RegisteredApplications / Capabilities (appears in Windows Settings -> Default Apps)
    WriteRegSz(HKEY_LOCAL_MACHINE, kCapabilitiesKey, L"ApplicationName", L"Notepad Classic");
    WriteRegSz(HKEY_LOCAL_MACHINE, kCapabilitiesKey, L"ApplicationDescription", L"Classic Windows 10 plain-text Notepad.");
    std::wstring fileAssocKey = std::wstring(kCapabilitiesKey) + L"\\FileAssociations";
    for (const wchar_t* ext : kManagedExtensions) {
        WriteRegSz(HKEY_LOCAL_MACHINE, fileAssocKey.c_str(), ext, kProgIdText);
        WriteRegSz(HKEY_LOCAL_MACHINE, (std::wstring(kAppsClassKey) + L"\\SupportedTypes").c_str(), ext, L"");
        WriteRegSz(HKEY_LOCAL_MACHINE, (std::wstring(L"SOFTWARE\\Classes\\") + ext + L"\\OpenWithProgids").c_str(), kProgIdText, L"");
    }
    WriteRegSz(HKEY_LOCAL_MACHINE, kRegAppsKey, L"NotepadClassic", kCapabilitiesKey);

    // Populate txtfilelegacy so .txt falls straight into Notepad Classic when Store Notepad is removed
    WriteRegSz(HKEY_LOCAL_MACHINE, kTxtFileLegacyKey, nullptr, L"Text Document");
    WriteRegSz(HKEY_LOCAL_MACHINE, (std::wstring(kTxtFileLegacyKey) + L"\\DefaultIcon").c_str(), nullptr, txtDocIcon, REG_EXPAND_SZ);
    WriteRegSz(HKEY_LOCAL_MACHINE, (std::wstring(kTxtFileLegacyKey) + L"\\shell\\open\\command").c_str(), nullptr, openCmd);
    WriteRegSz(HKEY_LOCAL_MACHINE, (std::wstring(kTxtFileLegacyKey) + L"\\shell\\edit\\command").c_str(), nullptr, openCmd);
    WriteRegSz(HKEY_LOCAL_MACHINE, (std::wstring(kTxtFileLegacyKey) + L"\\shell\\print\\command").c_str(), nullptr, printCmd);

    // Ensure Right-Click -> New -> Text Document works without Store Notepad
    WriteRegSz(HKEY_LOCAL_MACHINE, kTxtShellNewKey, L"NullFile", L"");

    // Populate default ProgId for .log/.ini/.inf/.scp/.wtx if currently unset
    for (const wchar_t* ext : kExtraDefaultExtensions) {
        std::wstring extKey = std::wstring(L"SOFTWARE\\Classes\\") + ext;
        std::wstring curDef;
        if (!ReadRegSz(HKEY_LOCAL_MACHINE, extKey.c_str(), nullptr, curDef) || curDef.empty()) {
            WriteRegSz(HKEY_LOCAL_MACHINE, extKey.c_str(), nullptr, kProgIdText);
        }
    }
    AppendLog(log, L"[OK] Registered file associations, Default Apps capabilities, and 'New -> Text Document'.");

    // 5. Optional context menu
    if (opts.addContextMenu) {
        WriteRegSz(HKEY_LOCAL_MACHINE, kContextMenuKey, nullptr, L"Edit in Notepad");
        WriteRegSz(HKEY_LOCAL_MACHINE, kContextMenuKey, L"Icon", iconPath);
        WriteRegSz(HKEY_LOCAL_MACHINE, (std::wstring(kContextMenuKey) + L"\\command").c_str(), nullptr, openCmd);
        AppendLog(log, L"[OK] Added 'Edit in Notepad' context menu.");
    } else {
        DeleteRegTree(HKEY_LOCAL_MACHINE, kContextMenuKey);
    }

    // 6. Optional Start Menu shortcut
    std::wstring lnkPath = GetStartMenuShortcutPath();
    if (opts.createStartMenuShortcut && !lnkPath.empty()) {
        if (CreateShortcutLnk(lnkPath, exePath, L"Creates and edits plain text files.")) {
            AppendLog(log, L"[OK] Created Start Menu shortcut: " + lnkPath);
        } else {
            AppendLog(log, L"[WARN] Could not create Start Menu shortcut.");
        }
    } else if (!lnkPath.empty() && PathExists(lnkPath)) {
        DeleteFileW(lnkPath.c_str());
    }

    // 7. Optionally remove Windows 11 Store Notepad (reversible)
    if (opts.removeStoreNotepad && pre.storeNotepadInstalled) {
        AppendLog(log, L"Removing Windows 11 Store Notepad package for seamless takeover...");
        DWORD exitCode = 0;
        std::wstring psOut;
        std::wstring psCmd = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"$ErrorActionPreference = 'Stop'; Get-AppxPackage -Name Microsoft.WindowsNotepad | Remove-AppxPackage\"";
        if (RunHiddenProcess(psCmd, exitCode, psOut) && exitCode == 0) {
            AppendLog(log, L"[OK] Removed Windows 11 Store Notepad (can be restored any time).");
            // Update backup flag so Restore knows we removed it
            WriteIniStr(GetBackupFilePath(), L"Store", L"RemovedByUs", L"1");

            // Clean up any stale HKCU App Paths pointing to WindowsApps\Microsoft.WindowsNotepad
            std::wstring hkcuAppPath;
            if (ReadRegSz(HKEY_CURRENT_USER, kAppPathsHkcuKey, nullptr, hkcuAppPath)
                && ContainsIgnoreCase(hkcuAppPath, L"Microsoft.WindowsNotepad")) {
                DeleteRegTree(HKEY_CURRENT_USER, kAppPathsHkcuKey);
            }
        } else {
            AppendLog(log, L"[WARN] Could not remove Store Notepad automatically (exit " + std::to_wstring(exitCode) + L"). You can uninstall 'Notepad' manually from Settings -> Installed Apps.");
            if (!psOut.empty()) AppendLog(log, psOut);
        }
    } else if (!opts.removeStoreNotepad && pre.storeNotepadInstalled) {
        AppendLog(log, L"[INFO] Kept Windows 11 Store Notepad installed (coexist mode). Disable the Store Notepad alias in Settings -> App Execution Aliases if desired.");
    }

    // 8. Register in Windows Settings -> Installed Apps (Uninstall entry)
    WriteRegSz(HKEY_LOCAL_MACHINE, NC_UNINSTALL_REGKEY, L"DisplayName", L"Notepad Classic (Windows 10 Notepad Replacement)");
    WriteRegSz(HKEY_LOCAL_MACHINE, NC_UNINSTALL_REGKEY, L"DisplayIcon", iconPath);
    WriteRegSz(HKEY_LOCAL_MACHINE, NC_UNINSTALL_REGKEY, L"Publisher", L"Notepad Classic");
    WriteRegSz(HKEY_LOCAL_MACHINE, NC_UNINSTALL_REGKEY, L"DisplayVersion", NC_VERSION_STRING_W);
    WriteRegSz(HKEY_LOCAL_MACHINE, NC_UNINSTALL_REGKEY, L"InstallLocation", installDir);
    WriteRegSz(HKEY_LOCAL_MACHINE, NC_UNINSTALL_REGKEY, L"UninstallString", L"\"" + setupCopyPath + L"\" --uninstall");
    WriteRegSz(HKEY_LOCAL_MACHINE, NC_UNINSTALL_REGKEY, L"QuietUninstallString", L"\"" + setupCopyPath + L"\" --uninstall --quiet");
    WriteRegDword(HKEY_LOCAL_MACHINE, NC_UNINSTALL_REGKEY, L"NoModify", 1);
    WriteRegDword(HKEY_LOCAL_MACHINE, NC_UNINSTALL_REGKEY, L"NoRepair", 1);
    AppendLog(log, L"[OK] Registered in Windows Installed Apps (Add/Remove Programs).");

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    AppendLog(log, L"Done! Notepad Classic is now active across Windows.");
    return true;
}

bool UninstallAndRestoreWin11(std::wstring& log, bool& outNeedsStoreDownload) {
    log.clear();
    outNeedsStoreDownload = false;

    if (!IsProcessElevated()) {
        AppendLog(log, L"ERROR: Administrator privileges are required to restore Windows 11 Notepad.");
        return false;
    }

    std::wstring backupFile = GetBackupFilePath();
    bool hasBackup = PathExists(backupFile);

    // 1. Restore IFEO notepad.exe to Windows 11 default AppExecutionAliasRedirect
    std::wstring winDir = GetWindowsDir();
    const std::wstring defaultTargets[3] = {
        winDir + L"\\System32\\notepad.exe",
        winDir + L"\\SysWOW64\\notepad.exe",
        winDir + L"\\notepad.exe",
    };

    if (hasBackup && ReadIniStr(backupFile, L"IFEO", L"HadUseFilter", L"1") != L"1") {
        DeleteRegVal(HKEY_LOCAL_MACHINE, kIfeoBaseKey, L"UseFilter");
    } else {
        DWORD useFilter = hasBackup ? static_cast<DWORD>(_wtoi(ReadIniStr(backupFile, L"IFEO", L"UseFilter", L"1").c_str())) : 1;
        WriteRegDword(HKEY_LOCAL_MACHINE, kIfeoBaseKey, L"UseFilter", useFilter);
    }
    for (int i = 0; i < 3; ++i) {
        std::wstring sub = std::wstring(kIfeoBaseKey) + L"\\" + std::to_wstring(i);
        std::wstring sec = L"IFEO_" + std::to_wstring(i);

        DeleteRegVal(HKEY_LOCAL_MACHINE, sub.c_str(), L"Debugger");

        if (hasBackup && ReadIniStr(backupFile, sec.c_str(), L"Existed", L"1") != L"1") {
            DeleteRegTree(HKEY_LOCAL_MACHINE, sub.c_str());
        } else if (hasBackup) {
            std::wstring prevDbg = ReadIniStr(backupFile, sec.c_str(), L"Debugger", L"");
            if (!prevDbg.empty()) {
                WriteRegSz(HKEY_LOCAL_MACHINE, sub.c_str(), L"Debugger", prevDbg);
            }
            std::wstring prevFilter = ReadIniStr(backupFile, sec.c_str(), L"FilterFullPath", defaultTargets[i].c_str());
            WriteRegSz(HKEY_LOCAL_MACHINE, sub.c_str(), L"FilterFullPath", prevFilter);

            std::wstring hadAlias = ReadIniStr(backupFile, sec.c_str(), L"HadAliasRedirect", L"0");
            if (hadAlias == L"1") {
                DWORD aliasVal = static_cast<DWORD>(_wtoi(ReadIniStr(backupFile, sec.c_str(), L"AliasRedirect", L"1").c_str()));
                std::wstring pkgs = ReadIniStr(backupFile, sec.c_str(), L"AliasRedirectPackages", L"*");
                WriteRegDword(HKEY_LOCAL_MACHINE, sub.c_str(), L"AppExecutionAliasRedirect", aliasVal);
                WriteRegSz(HKEY_LOCAL_MACHINE, sub.c_str(), L"AppExecutionAliasRedirectPackages", pkgs);
            }
        } else {
            WriteRegSz(HKEY_LOCAL_MACHINE, sub.c_str(), L"FilterFullPath", defaultTargets[i]);
            WriteRegDword(HKEY_LOCAL_MACHINE, sub.c_str(), L"AppExecutionAliasRedirect", 1);
            WriteRegSz(HKEY_LOCAL_MACHINE, sub.c_str(), L"AppExecutionAliasRedirectPackages", L"*");
        }
    }
    AppendLog(log, L"[OK] Restored IFEO notepad.exe to Windows 11 defaults.");

    // Remove or restore HKLM App Paths entry
    if (!hasBackup || ReadIniStr(backupFile, L"Registry", L"HadAppPath", L"0") != L"1") {
        DeleteRegTree(HKEY_LOCAL_MACHINE, kAppPathsHklmKey);
    } else {
        RestoreRegValue(backupFile, L"Registry", L"AppPath", kAppPathsHklmKey, nullptr);
        RestoreRegValue(backupFile, L"Registry", L"AppPathDir", kAppPathsHklmKey, L"Path");
    }

    // 2. Clean up ProgID, Applications, Capabilities, Context Menu
    DeleteRegTree(HKEY_LOCAL_MACHINE, (std::wstring(L"SOFTWARE\\Classes\\") + kProgIdText).c_str());
    DeleteRegTree(HKEY_LOCAL_MACHINE, kAppsClassKey);
    DeleteRegTree(HKEY_LOCAL_MACHINE, L"SOFTWARE\\NotepadClassic");
    DeleteRegVal(HKEY_LOCAL_MACHINE, kRegAppsKey, L"NotepadClassic");
    DeleteRegTree(HKEY_LOCAL_MACHINE, kContextMenuKey);

    for (const wchar_t* ext : kManagedExtensions) {
        std::wstring owp = std::wstring(L"SOFTWARE\\Classes\\") + ext + L"\\OpenWithProgids";
        DeleteRegVal(HKEY_LOCAL_MACHINE, owp.c_str(), kProgIdText);
    }

    for (const wchar_t* ext : kExtraDefaultExtensions) {
        std::wstring extKey = std::wstring(L"SOFTWARE\\Classes\\") + ext;
        std::wstring curDef;
        if (ReadRegSz(HKEY_LOCAL_MACHINE, extKey.c_str(), nullptr, curDef) && curDef == kProgIdText) {
            std::wstring prevDef = hasBackup ? ReadIniStr(backupFile, L"ExtDefaults", ext, L"") : L"";
            if (prevDef.empty()) {
                DeleteRegVal(HKEY_LOCAL_MACHINE, extKey.c_str(), nullptr);
            } else {
                WriteRegSz(HKEY_LOCAL_MACHINE, extKey.c_str(), nullptr, prevDef);
            }
        }
    }

    // Restore txtfilelegacy & .txt\ShellNew to original state
    const std::wstring legacyKey = kTxtFileLegacyKey;
    for (const LegacyVerb& v : kLegacyVerbs) {
        std::wstring verbKey = legacyKey + L"\\shell\\" + v.verb;
        std::wstring cmdKey = verbKey + L"\\command";
        if (!hasBackup || ReadIniStr(backupFile, L"TxtLegacy", v.hadKey, L"0") != L"1") {
            DeleteRegTree(HKEY_LOCAL_MACHINE, verbKey.c_str());
        } else if (ReadIniStr(backupFile, L"TxtLegacy", (std::wstring(L"Had") + v.commandKey).c_str()).empty()) {
            // Restoring from a v1.0.0 backup that recorded presence but not the original command string
            WriteRegSz(HKEY_LOCAL_MACHINE, cmdKey.c_str(), nullptr, v.inboxFallback, REG_EXPAND_SZ);
        } else {
            RestoreRegValue(backupFile, L"TxtLegacy", v.commandKey, cmdKey, nullptr);
        }
    }
    if (!hasBackup || ReadIniStr(backupFile, L"TxtLegacy", L"HadDefaultIcon", L"0") != L"1") {
        DeleteRegTree(HKEY_LOCAL_MACHINE, (legacyKey + L"\\DefaultIcon").c_str());
    } else {
        RestoreRegValue(backupFile, L"TxtLegacy", L"DefaultIcon", legacyKey + L"\\DefaultIcon", nullptr);
    }
    if (hasBackup) {
        RestoreRegValue(backupFile, L"TxtLegacy", L"Default", legacyKey, nullptr);
    } else {
        DeleteRegVal(HKEY_LOCAL_MACHINE, kTxtFileLegacyKey, nullptr);
    }
    if (!hasBackup || ReadIniStr(backupFile, L"Registry", L"TxtShellNewExisted", L"0") != L"1") {
        DeleteRegTree(HKEY_LOCAL_MACHINE, kTxtShellNewKey);
    }
    AppendLog(log, L"[OK] Removed Notepad Classic file associations and context menu.");

    // 3. Remove Start Menu shortcut & Uninstall registry key
    std::wstring lnkPath = GetStartMenuShortcutPath();
    if (!lnkPath.empty() && PathExists(lnkPath)) {
        DeleteFileW(lnkPath.c_str());
        AppendLog(log, L"[OK] Removed Start Menu shortcut.");
    }
    DeleteRegTree(HKEY_LOCAL_MACHINE, NC_UNINSTALL_REGKEY);

    // 4. Restore Windows 11 Store Notepad if it's currently missing
    std::wstring curFull, curRoot;
    if (!FindStoreNotepadInRegistry(curFull, curRoot)) {
        AppendLog(log, L"Restoring Windows 11 Store Notepad...");
        bool restored = false;

        // Try offline re-register from backed-up PackageRoot or AllUsers WindowsApps manifest
        std::wstring savedRoot = hasBackup ? ReadIniStr(backupFile, L"Store", L"PackageRoot", L"") : L"";
        std::wstring manifestCandidate = savedRoot.empty() ? L"" : (savedRoot + L"\\AppxManifest.xml");

        DWORD exitCode = 1;
        std::wstring psOut;
        if (!manifestCandidate.empty() && PathExists(manifestCandidate)) {
            std::wstring escapedManifest;
            for (wchar_t ch : manifestCandidate) {
                escapedManifest.push_back(ch);
                if (ch == L'\'') escapedManifest.push_back(L'\'');
            }
            std::wstring psCmd = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"$ErrorActionPreference = 'Stop'; Add-AppxPackage -DisableDevelopmentMode -Register '" + escapedManifest + L"'\"";
            if (RunHiddenProcess(psCmd, exitCode, psOut) && exitCode == 0) {
                restored = true;
                AppendLog(log, L"[OK] Re-registered Windows 11 Store Notepad offline from local package.");
            }
        }

        if (!restored) {
            // Stop on non-terminating Add-AppxPackage errors so we fall through to winget/Store instead of returning 0.
            std::wstring psAllUsers = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"$ErrorActionPreference = 'Stop'; $p = Get-AppxPackage -AllUsers -Name Microsoft.WindowsNotepad | Select-Object -First 1; if ($p) { Add-AppxPackage -DisableDevelopmentMode -Register (Join-Path $p.InstallLocation 'AppxManifest.xml'); exit 0 } else { exit 2 }\"";
            if (RunHiddenProcess(psAllUsers, exitCode, psOut) && exitCode == 0) {
                restored = true;
                AppendLog(log, L"[OK] Re-registered Windows 11 Store Notepad from provisioned system package.");
            }
        }

        if (!restored) {
            // Try winget MS Store restore silently
            std::wstring wingetCmd = L"winget.exe install --id 9MSMLRH6LZF3 --source msstore --accept-package-agreements --accept-source-agreements --silent";
            if (RunHiddenProcess(wingetCmd, exitCode, psOut, 180000) && exitCode == 0) {
                restored = true;
                AppendLog(log, L"[OK] Reinstalled Windows 11 Notepad via Microsoft Store (winget).");
            }
        }

        if (!restored) {
            outNeedsStoreDownload = true;
            AppendLog(log, L"[NOTE] Windows 11 Notepad package was no longer cached locally. You can reinstall it in 1 click from Microsoft Store (Windows Notepad).");
        }
    } else {
        AppendLog(log, L"[OK] Windows 11 Store Notepad is already installed.");
    }

    // 5. Remove installed files and backup directory
    std::wstring installDir = GetDefaultInstallDir();
    std::wstring exePath = installDir + L"\\" + NC_EDITOR_EXE_NAME;
    std::wstring setupCopyPath = installDir + L"\\" + NC_SETUP_EXE_NAME;

    if (PathExists(exePath)) {
        if (!DeleteFileW(exePath.c_str())) {
            MoveFileExW(exePath.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
            AppendLog(log, L"[NOTE] NotepadClassic.exe was in use and is scheduled for deletion on reboot.");
        }
    }

    wchar_t selfPath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
    if (PathExists(setupCopyPath)) {
        if (_wcsicmp(selfPath, setupCopyPath.c_str()) == 0) {
            MoveFileExW(setupCopyPath.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
            MoveFileExW(installDir.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        } else {
            DeleteFileW(setupCopyPath.c_str());
            RemoveDirectoryW(installDir.c_str());
        }
    } else {
        RemoveDirectoryW(installDir.c_str());
    }

    if (hasBackup) {
        DeleteFileW(backupFile.c_str());
        size_t slash = backupFile.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            RemoveDirectoryW(backupFile.substr(0, slash).c_str());
        }
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    AppendLog(log, L"Done! Windows 11 Notepad defaults have been restored.");
    return true;
}

} // namespace nc
