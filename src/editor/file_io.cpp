#include "file_io.h"
#include "edit_ops.h"
#include "../common/version.h"

#include <commctrl.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <optional>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace nc {

namespace {

constexpr DWORD kEncodingComboId = 2001;
constexpr DWORD kEncItemAuto     = 100;
constexpr DWORD kEncItemAnsi     = 101;
constexpr DWORD kEncItemUtf16Le  = 102;
constexpr DWORD kEncItemUtf16Be  = 103;
constexpr DWORD kEncItemUtf8     = 104;
constexpr DWORD kEncItemUtf8Bom  = 105;

DWORD EncodingToComboItem(TextEncoding enc) {
    switch (enc) {
    case TextEncoding::Ansi:    return kEncItemAnsi;
    case TextEncoding::Utf16Le: return kEncItemUtf16Le;
    case TextEncoding::Utf16Be: return kEncItemUtf16Be;
    case TextEncoding::Utf8:    return kEncItemUtf8;
    case TextEncoding::Utf8Bom: return kEncItemUtf8Bom;
    }
    return kEncItemUtf8;
}

TextEncoding ComboItemToEncoding(DWORD item) {
    switch (item) {
    case kEncItemAnsi:    return TextEncoding::Ansi;
    case kEncItemUtf16Le: return TextEncoding::Utf16Le;
    case kEncItemUtf16Be: return TextEncoding::Utf16Be;
    case kEncItemUtf8Bom: return TextEncoding::Utf8Bom;
    case kEncItemUtf8:
    default:              return TextEncoding::Utf8;
    }
}

bool FileExists(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool ReadFileBytes(const std::wstring& path, std::vector<uint8_t>& outBytes, DWORD& outErr) {
    outErr = ERROR_SUCCESS;
    HANDLE hFile = CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
        nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        outErr = GetLastError();
        return false;
    }

    LARGE_INTEGER fileSize{};
    if (!GetFileSizeEx(hFile, &fileSize)) {
        outErr = GetLastError();
        CloseHandle(hFile);
        return false;
    }

    // Guard against huge files (> 256 MB) that could exhaust Win32 EDIT memory
    if (fileSize.QuadPart > 256LL * 1024 * 1024) {
        outErr = ERROR_FILE_TOO_LARGE;
        CloseHandle(hFile);
        return false;
    }

    outBytes.resize(static_cast<size_t>(fileSize.QuadPart));
    size_t totalRead = 0;
    while (totalRead < outBytes.size()) {
        DWORD toRead = static_cast<DWORD>(std::min<size_t>(outBytes.size() - totalRead, 64 * 1024 * 1024));
        DWORD bytesRead = 0;
        if (!ReadFile(hFile, outBytes.data() + totalRead, toRead, &bytesRead, nullptr)) {
            outErr = GetLastError();
            CloseHandle(hFile);
            return false;
        }
        if (bytesRead == 0) break;
        totalRead += bytesRead;
    }
    outBytes.resize(totalRead);
    CloseHandle(hFile);
    return true;
}

bool WriteFileBytes(const std::wstring& path, const std::vector<uint8_t>& bytes, DWORD& outErr) {
    outErr = ERROR_SUCCESS;
    HANDLE hFile = CreateFileW(
        path.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ,
        nullptr,
        OPEN_ALWAYS, // Preserves existing HIDDEN/SYSTEM attributes (CREATE_ALWAYS fails with ACCESS_DENIED)
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        outErr = GetLastError();
        return false;
    }

    size_t totalWritten = 0;
    while (totalWritten < bytes.size()) {
        DWORD toWrite = static_cast<DWORD>(std::min<size_t>(bytes.size() - totalWritten, 64 * 1024 * 1024));
        DWORD written = 0;
        if (!WriteFile(hFile, bytes.data() + totalWritten, toWrite, &written, nullptr)) {
            outErr = GetLastError();
            CloseHandle(hFile);
            return false;
        }
        totalWritten += written;
    }

    // Truncate any remaining bytes if the overwritten file was previously longer.
    if (!SetEndOfFile(hFile)) {
        outErr = GetLastError();
        CloseHandle(hFile);
        return false;
    }

    CloseHandle(hFile);
    return true;
}

std::wstring FormatWin32Error(DWORD err) {
    wchar_t* msgBuf = nullptr;
    DWORD len = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        err,
        0,
        reinterpret_cast<LPWSTR>(&msgBuf),
        0,
        nullptr);
    std::wstring res;
    if (len > 0 && msgBuf) {
        res.assign(msgBuf, len);
        LocalFree(msgBuf);
        while (!res.empty() && (res.back() == L'\r' || res.back() == L'\n')) {
            res.pop_back();
        }
    } else {
        res = L"Error code " + std::to_wstring(err);
    }
    return res;
}

std::wstring ResolveFullPath(const std::wstring& input) {
    DWORD needed = GetFullPathNameW(input.c_str(), 0, nullptr, nullptr);
    if (needed == 0) return input;
    std::wstring buf(needed, L'\0');
    DWORD written = GetFullPathNameW(input.c_str(), needed, buf.data(), nullptr);
    if (written == 0) return input;
    buf.resize(written);
    return buf;
}

bool HasExtension(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    size_t dot = path.find_last_of(L'.');
    return dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash);
}

bool SaveToPath(AppState& app, const std::wstring& path, TextEncoding encoding) {
    std::wstring editText = GetEditText(app.hEdit);
    if (encoding == TextEncoding::Ansi && AnsiEncodingLosesText(editText)) {
        std::wstring warn = path
            + L"\n\nThis file contains characters in Unicode format which will be lost if you save this file as an ANSI encoded text file."
              L" To keep the Unicode information, click Cancel, then use Save As and select one of the Unicode options from the Encoding list."
              L"\n\nContinue?";
        if (MessageBoxW(app.hMainWnd, warn.c_str(), NC_APP_NAME_W, MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) {
            return false;
        }
    }
    std::vector<uint8_t> encoded = EncodeText(editText, encoding, app.lineEnding);

    DWORD err = ERROR_SUCCESS;
    if (!WriteFileBytes(path, encoded, err)) {
        std::wstring msg = L"Cannot save \"" + path + L"\".\n\n" + FormatWin32Error(err);
        MessageBoxW(app.hMainWnd, msg.c_str(), NC_APP_NAME_W, MB_OK | MB_ICONERROR);
        return false;
    }

    app.filePath = path;
    app.encoding = encoding;
    app.modified = false;
    SendMessageW(app.hEdit, EM_SETMODIFY, FALSE, 0);
    UpdateWindowTitle(app);
    UpdateStatusBar(app);
    return true;
}

} // namespace

std::wstring GetDisplayFileName(const std::wstring& fullPath) {
    if (fullPath.empty()) {
        return L"Untitled";
    }
    size_t pos = fullPath.find_last_of(L"\\/");
    if (pos == std::wstring::npos) {
        return fullPath;
    }
    return fullPath.substr(pos + 1);
}

bool ShouldAppendDotLogTimestamp(const std::wstring& editText) {
    if (editText.size() < 4) return false;
    if (editText.compare(0, 4, L".LOG") != 0) return false;
    if (editText.size() == 4) return true;
    return editText[4] == L'\r' || editText[4] == L'\n';
}

bool ConfirmSaveIfModified(AppState& app) {
    bool isDirty = app.modified || (app.hEdit && SendMessageW(app.hEdit, EM_GETMODIFY, 0, 0) != 0);
    if (!isDirty) {
        return true;
    }

    std::wstring target = app.filePath.empty() ? L"Untitled" : app.filePath;
    std::wstring mainInst = L"Do you want to save changes to " + target + L"?";

    constexpr int kBtnSave = 1001;
    constexpr int kBtnDontSave = 1002;
    TASKDIALOG_BUTTON buttons[] = {
        { kBtnSave,     L"&Save" },
        { kBtnDontSave, L"Do&n't Save" },
        { IDCANCEL,     L"Cancel" },
    };

    TASKDIALOGCONFIG cfg{};
    cfg.cbSize = sizeof(cfg);
    cfg.hwndParent = app.hMainWnd;
    cfg.dwFlags = TDF_POSITION_RELATIVE_TO_WINDOW | TDF_ALLOW_DIALOG_CANCELLATION;
    cfg.pszWindowTitle = NC_APP_NAME_W;
    cfg.pszMainInstruction = mainInst.c_str();
    cfg.pButtons = buttons;
    cfg.cButtons = ARRAYSIZE(buttons);
    cfg.nDefaultButton = kBtnSave;

    int pressed = IDCANCEL;
    if (SUCCEEDED(TaskDialogIndirect(&cfg, &pressed, nullptr, nullptr))) {
        if (pressed == kBtnSave) {
            return SaveCurrentFile(app);
        }
        if (pressed == kBtnDontSave) {
            return true;
        }
        return false;
    }

    // Fallback to classic MessageBox if TaskDialog fails
    int mb = MessageBoxW(app.hMainWnd, mainInst.c_str(), NC_APP_NAME_W, MB_YESNOCANCEL | MB_ICONWARNING);
    if (mb == IDYES) return SaveCurrentFile(app);
    if (mb == IDNO) return true;
    return false;
}

bool LoadFileIntoEditor(
    AppState& app,
    const std::wstring& path,
    ForcedEncoding forced,
    bool interactiveCreatePrompt,
    std::optional<TextEncoding> explicitEncoding) {
    if (path.empty()) return false;

    std::wstring candidate = path;
    if (!FileExists(candidate) && !HasExtension(candidate)) {
        std::wstring withTxt = candidate + L".txt";
        if (FileExists(withTxt)) {
            candidate = withTxt;
        }
    }

    std::wstring resolved = ResolveFullPath(candidate);

    if (!FileExists(resolved)) {
        if (!interactiveCreatePrompt) {
            std::wstring msg = L"Cannot find the " + resolved + L" file.";
            MessageBoxW(app.hMainWnd, msg.c_str(), NC_APP_NAME_W, MB_OK | MB_ICONWARNING);
            return false;
        }

        std::wstring prompt = L"Cannot find the " + resolved + L" file.\n\nDo you want to create a new file?";
        int choice = MessageBoxW(app.hMainWnd, prompt.c_str(), NC_APP_NAME_W, MB_YESNOCANCEL | MB_ICONWARNING);
        if (choice == IDYES) {
            DWORD err = ERROR_SUCCESS;
            std::vector<uint8_t> empty;
            if (!WriteFileBytes(resolved, empty, err)) {
                std::wstring errMsg = L"Cannot create \"" + resolved + L"\".\n\n" + FormatWin32Error(err);
                MessageBoxW(app.hMainWnd, errMsg.c_str(), NC_APP_NAME_W, MB_OK | MB_ICONERROR);
                return false;
            }
            app.filePath = resolved;
            app.encoding = (forced == ForcedEncoding::Ansi)
                ? TextEncoding::Ansi
                : (forced == ForcedEncoding::Utf16Le ? TextEncoding::Utf16Le : TextEncoding::Utf8);
            app.lineEnding = LineEnding::CrLf;
            SetEditTextClean(app, L"");
            return true;
        }
        return false;
    }

    std::vector<uint8_t> bytes;
    DWORD err = ERROR_SUCCESS;
    if (!ReadFileBytes(resolved, bytes, err)) {
        std::wstring msg = (err == ERROR_FILE_TOO_LARGE)
            ? L"File \"" + resolved + L"\" is too large for Notepad Classic."
            : L"Cannot open \"" + resolved + L"\".\n\n" + FormatWin32Error(err);
        MessageBoxW(app.hMainWnd, msg.c_str(), NC_APP_NAME_W, MB_OK | MB_ICONERROR);
        return false;
    }

    DecodedDocument doc = explicitEncoding.has_value()
        ? DecodeBufferAs(bytes.data(), bytes.size(), *explicitEncoding)
        : DecodeBuffer(bytes.data(), bytes.size(), forced);
    app.filePath = resolved;
    app.encoding = doc.encoding;
    app.lineEnding = doc.lineEnding;
    SetEditTextClean(app, doc.textForEdit);

    // Classic Notepad .LOG diary feature
    if (ShouldAppendDotLogTimestamp(doc.textForEdit)) {
        std::wstring addition;
        if (!doc.textForEdit.empty() && doc.textForEdit.back() != L'\n') {
            addition += L"\r\n";
        }
        addition += FormatCurrentTimeDate();
        addition += L"\r\n";

        int len = GetWindowTextLengthW(app.hEdit);
        SendMessageW(app.hEdit, EM_SETSEL, static_cast<WPARAM>(len), static_cast<LPARAM>(len));
        SendMessageW(app.hEdit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(addition.c_str()));
        SendMessageW(app.hEdit, EM_SCROLLCARET, 0, 0);
        app.modified = true;
        SendMessageW(app.hEdit, EM_SETMODIFY, TRUE, 0);
        UpdateWindowTitle(app);
        UpdateStatusBar(app);
    }

    return true;
}

bool SaveCurrentFile(AppState& app) {
    if (app.filePath.empty()) {
        return SaveFileAs(app);
    }
    return SaveToPath(app, app.filePath, app.encoding);
}

bool SaveFileAs(AppState& app) {
    ComPtr<IFileSaveDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
        return false;
    }

    COMDLG_FILTERSPEC filters[] = {
        { L"Text Documents (*.txt)", L"*.txt" },
        { L"All Files (*.*)",        L"*.*"   },
    };
    dlg->SetFileTypes(ARRAYSIZE(filters), filters);
    dlg->SetFileTypeIndex(1);
    dlg->SetDefaultExtension(L"txt");
    dlg->SetOptions(FOS_OVERWRITEPROMPT | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);

    if (!app.filePath.empty()) {
        dlg->SetFileName(GetDisplayFileName(app.filePath).c_str());
    } else {
        dlg->SetFileName(L"*.txt");
    }

    ComPtr<IFileDialogCustomize> cust;
    if (SUCCEEDED(dlg.As(&cust))) {
        cust->StartVisualGroup(2000, L"Encoding:");
        cust->AddComboBox(kEncodingComboId);
        cust->AddControlItem(kEncodingComboId, kEncItemAnsi,    L"ANSI");
        cust->AddControlItem(kEncodingComboId, kEncItemUtf16Le, L"UTF-16 LE");
        cust->AddControlItem(kEncodingComboId, kEncItemUtf16Be, L"UTF-16 BE");
        cust->AddControlItem(kEncodingComboId, kEncItemUtf8,    L"UTF-8");
        cust->AddControlItem(kEncodingComboId, kEncItemUtf8Bom, L"UTF-8 with BOM");
        cust->SetSelectedControlItem(kEncodingComboId, EncodingToComboItem(app.encoding));
        cust->EndVisualGroup();
    }

    if (FAILED(dlg->Show(app.hMainWnd))) {
        return false;
    }

    TextEncoding chosenEnc = app.encoding;
    if (cust) {
        DWORD selectedItem = kEncItemUtf8;
        if (SUCCEEDED(cust->GetSelectedControlItem(kEncodingComboId, &selectedItem))) {
            chosenEnc = ComboItemToEncoding(selectedItem);
        }
    }

    ComPtr<IShellItem> item;
    if (FAILED(dlg->GetResult(&item)) || !item) {
        return false;
    }

    PWSTR pszPath = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) || !pszPath) {
        return false;
    }
    std::wstring outPath = pszPath;
    CoTaskMemFree(pszPath);

    return SaveToPath(app, outPath, chosenEnc);
}

bool OpenFileDialogAndLoad(AppState& app) {
    if (!ConfirmSaveIfModified(app)) {
        return false;
    }

    ComPtr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
        return false;
    }

    COMDLG_FILTERSPEC filters[] = {
        { L"Text Documents (*.txt)", L"*.txt" },
        { L"All Files (*.*)",        L"*.*"   },
    };
    dlg->SetFileTypes(ARRAYSIZE(filters), filters);
    dlg->SetFileTypeIndex(1);
    dlg->SetOptions(FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);

    ComPtr<IFileDialogCustomize> cust;
    if (SUCCEEDED(dlg.As(&cust))) {
        cust->StartVisualGroup(2000, L"Encoding:");
        cust->AddComboBox(kEncodingComboId);
        cust->AddControlItem(kEncodingComboId, kEncItemAuto,    L"Auto-Detect");
        cust->AddControlItem(kEncodingComboId, kEncItemAnsi,    L"ANSI");
        cust->AddControlItem(kEncodingComboId, kEncItemUtf16Le, L"UTF-16 LE");
        cust->AddControlItem(kEncodingComboId, kEncItemUtf16Be, L"UTF-16 BE");
        cust->AddControlItem(kEncodingComboId, kEncItemUtf8,    L"UTF-8");
        cust->AddControlItem(kEncodingComboId, kEncItemUtf8Bom, L"UTF-8 with BOM");
        cust->SetSelectedControlItem(kEncodingComboId, kEncItemAuto);
        cust->EndVisualGroup();
    }

    if (FAILED(dlg->Show(app.hMainWnd))) {
        return false;
    }

    std::optional<TextEncoding> explicitOverride;
    if (cust) {
        DWORD selectedItem = kEncItemAuto;
        if (SUCCEEDED(cust->GetSelectedControlItem(kEncodingComboId, &selectedItem)) && selectedItem != kEncItemAuto) {
            explicitOverride = ComboItemToEncoding(selectedItem);
        }
    }

    ComPtr<IShellItem> item;
    if (FAILED(dlg->GetResult(&item)) || !item) {
        return false;
    }

    PWSTR pszPath = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) || !pszPath) {
        return false;
    }
    std::wstring chosenPath = pszPath;
    CoTaskMemFree(pszPath);

    return LoadFileIntoEditor(app, chosenPath, ForcedEncoding::Auto, false, explicitOverride);
}

void NewDocument(AppState& app) {
    if (!ConfirmSaveIfModified(app)) {
        return;
    }
    app.filePath.clear();
    app.encoding = TextEncoding::Utf8;
    app.lineEnding = LineEnding::CrLf;
    SetEditTextClean(app, L"");
}

void LaunchNewWindow() {
    wchar_t exePath[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return;

    std::wstring cmd = L"\"";
    cmd += exePath;
    cmd += L"\"";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(exePath, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

} // namespace nc
