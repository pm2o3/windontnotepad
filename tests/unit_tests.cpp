#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "../src/common/cmdline.h"
#include "../src/editor/app.h"
#include "../src/editor/edit_ops.h"
#include "../src/editor/encoding.h"
#include "../src/editor/file_io.h"
#include "../src/editor/find_replace.h"
#include "../src/editor/print.h"

#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace nc {

// Lightweight stubs for editor window UI callbacks during unit tests
void UpdateWindowTitle(AppState& /*app*/) {}
void UpdateStatusBar(AppState& /*app*/) {}
void LayoutChildren(AppState& app) {
    if (app.hEdit) {
        MoveWindow(app.hEdit, 0, 0, 400, 300, FALSE);
    }
}
void ApplyFont(AppState& /*app*/) {}

} // namespace nc

using namespace nc;

namespace {

int g_passed = 0;
int g_failed = 0;

#define EXPECT_TRUE(cond) do { \
    if (cond) { \
        ++g_passed; \
    } else { \
        ++g_failed; \
        std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " Expected true: " << #cond << "\n"; \
    } \
} while (0)

#define EXPECT_EQ(a, b) do { \
    if ((a) == (b)) { \
        ++g_passed; \
    } else { \
        ++g_failed; \
        std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " Expected equal: " << #a << " == " << #b << "\n"; \
    } \
} while (0)

void TestCommandLineParsing() {
    {
        auto r = ParseCommandLine(L"\"C:\\Program Files\\NotepadClassic\\NotepadClassic.exe\"");
        EXPECT_TRUE(!r.viaIfeo);
        EXPECT_EQ(r.mode, LaunchMode::Edit);
        EXPECT_EQ(r.forcedEncoding, ForcedEncoding::Auto);
        EXPECT_TRUE(r.filePath.empty());
    }
    {
        auto r = ParseCommandLine(L"NotepadClassic.exe \"C:\\Users\\Alice\\My Notes.txt\"");
        EXPECT_TRUE(!r.viaIfeo);
        EXPECT_EQ(r.filePath, L"C:\\Users\\Alice\\My Notes.txt");
    }
    {
        // Unquoted path containing spaces (common in legacy Win32 shell/app calls)
        auto r = ParseCommandLine(L"NotepadClassic.exe C:\\Users\\Alice\\My Notes 2026.txt");
        EXPECT_EQ(r.filePath, L"C:\\Users\\Alice\\My Notes 2026.txt");
    }
    {
        auto r = ParseCommandLine(L"\"C:\\Program Files\\NotepadClassic\\NotepadClassic.exe\" --ifeo C:\\Windows\\System32\\notepad.exe");
        EXPECT_TRUE(r.viaIfeo);
        EXPECT_TRUE(r.filePath.empty());
    }
    {
        auto r = ParseCommandLine(L"\"C:\\Program Files\\NotepadClassic\\NotepadClassic.exe\" --ifeo C:\\Windows\\System32\\notepad.exe \"D:\\Docs\\Tax Notes.txt\"");
        EXPECT_TRUE(r.viaIfeo);
        EXPECT_EQ(r.filePath, L"D:\\Docs\\Tax Notes.txt");
    }
    {
        auto r = ParseCommandLine(L"NotepadClassic.exe --ifeo C:\\Windows\\System32\\notepad.exe D:\\Docs\\Unquoted With Spaces.txt");
        EXPECT_TRUE(r.viaIfeo);
        EXPECT_EQ(r.filePath, L"D:\\Docs\\Unquoted With Spaces.txt");
    }
    {
        auto r = ParseCommandLine(L"NotepadClassic.exe --ifeo notepad.exe /a /p \"C:\\test.txt\"");
        EXPECT_TRUE(r.viaIfeo);
        EXPECT_EQ(r.forcedEncoding, ForcedEncoding::Ansi);
        EXPECT_EQ(r.mode, LaunchMode::PrintDefault);
        EXPECT_EQ(r.filePath, L"C:\\test.txt");
    }
    {
        auto r = ParseCommandLine(L"NotepadClassic.exe --ifeo C:\\Windows\\notepad.exe /PT \"C:\\doc.txt\" \"HP LaserJet\" \"winspool\" \"Ne00:\"");
        EXPECT_TRUE(r.viaIfeo);
        EXPECT_EQ(r.mode, LaunchMode::PrintTo);
        EXPECT_EQ(r.filePath, L"C:\\doc.txt");
        EXPECT_EQ(r.printerName, L"HP LaserJet");
        EXPECT_EQ(r.driverName, L"winspool");
        EXPECT_EQ(r.portName, L"Ne00:");
    }
    {
        auto r = ParseCommandLine(L"NotepadClassic.exe /W C:\\unicode.txt");
        EXPECT_EQ(r.forcedEncoding, ForcedEncoding::Utf16Le);
        EXPECT_EQ(r.filePath, L"C:\\unicode.txt");
    }
}

void TestEncodingsAndLineEndings() {
    // Line ending normalization for EDIT / plain-text paste
    EXPECT_EQ(NormalizeLineEndingsForEdit(L"a\nb\rc\r\nd"), L"a\r\nb\r\nc\r\nd");
    EXPECT_EQ(NormalizeLineEndingsForEdit(L"\n\n"), L"\r\n\r\n");
    EXPECT_EQ(ConvertLineEndingsFromEdit(L"a\r\nb\r\nc", LineEnding::Lf), L"a\nb\nc");
    EXPECT_EQ(ConvertLineEndingsFromEdit(L"a\r\nb\r\nc", LineEnding::Cr), L"a\rb\rc");
    EXPECT_EQ(ConvertLineEndingsFromEdit(L"a\r\nb\r\nc", LineEnding::CrLf), L"a\r\nb\r\nc");

    // Empty file defaults to UTF-8 + CRLF (exact Win10 1903+ behavior)
    {
        auto d = DecodeBuffer(nullptr, 0);
        EXPECT_EQ(d.encoding, TextEncoding::Utf8);
        EXPECT_EQ(d.lineEnding, LineEnding::CrLf);
        EXPECT_TRUE(d.textForEdit.empty());
    }

    // Classic "Bush hid the facts" regression test: MUST decode as UTF-8, NOT garbage UTF-16!
    {
        const char* phrase = "Bush hid the facts";
        auto d = DecodeBuffer(reinterpret_cast<const uint8_t*>(phrase), std::strlen(phrase));
        EXPECT_EQ(d.encoding, TextEncoding::Utf8);
        EXPECT_EQ(d.textForEdit, L"Bush hid the facts");
    }

    // Tiny 4-byte plain-text files must NOT be misdetected as BOM-less UTF-16
    for (const char* tiny : { "test", ".LOG", "hi\r\n" }) {
        auto d = DecodeBuffer(reinterpret_cast<const uint8_t*>(tiny), std::strlen(tiny));
        EXPECT_EQ(d.encoding, TextEncoding::Utf8);
        EXPECT_EQ(d.textForEdit, std::wstring(tiny, tiny + std::strlen(tiny)));
    }

    // Genuine 4-byte BOM-less UTF-16 LE / BE must still be detected
    {
        const uint8_t le[] = { 'h', 0, 'i', 0 };
        const uint8_t be[] = { 0, 'h', 0, 'i' };
        auto dLe = DecodeBuffer(le, sizeof(le));
        auto dBe = DecodeBuffer(be, sizeof(be));
        EXPECT_EQ(dLe.encoding, TextEncoding::Utf16Le);
        EXPECT_EQ(dLe.textForEdit, L"hi");
        EXPECT_EQ(dBe.encoding, TextEncoding::Utf16Be);
        EXPECT_EQ(dBe.textForEdit, L"hi");
    }

    // Lossy ANSI detection (unless active system code page is already UTF-8)
    EXPECT_TRUE(!AnsiEncodingLosesText(L""));
    EXPECT_TRUE(!AnsiEncodingLosesText(L"plain\r\nascii 123"));
    EXPECT_EQ(AnsiEncodingLosesText(L"\u65E5 \u05D0 \u0E01"), GetACP() != CP_UTF8);

    // Round-trip UTF-8 (multi-byte Unicode + Unix LF)
    {
        std::wstring sample = L"Caf\u00E9 \u2014 \u65E5\u672C\u8A9E\r\nLine 2";
        auto bytes = EncodeText(sample, TextEncoding::Utf8, LineEnding::Lf);
        auto d = DecodeBuffer(bytes.data(), bytes.size());
        EXPECT_EQ(d.encoding, TextEncoding::Utf8);
        EXPECT_EQ(d.lineEnding, LineEnding::Lf);
        EXPECT_EQ(d.textForEdit, sample);
    }

    // Round-trip UTF-8 with BOM
    {
        std::wstring sample = L"Hello BOM\r\nWorld";
        auto bytes = EncodeText(sample, TextEncoding::Utf8Bom, LineEnding::CrLf);
        EXPECT_TRUE(bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF);
        auto d = DecodeBuffer(bytes.data(), bytes.size());
        EXPECT_EQ(d.encoding, TextEncoding::Utf8Bom);
        EXPECT_EQ(d.lineEnding, LineEnding::CrLf);
        EXPECT_EQ(d.textForEdit, sample);
    }

    // Round-trip UTF-16 LE
    {
        std::wstring sample = L"UTF-16 LE \u2713\r\nSecond";
        auto bytes = EncodeText(sample, TextEncoding::Utf16Le, LineEnding::Cr);
        EXPECT_TRUE(bytes.size() >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE);
        auto d = DecodeBuffer(bytes.data(), bytes.size());
        EXPECT_EQ(d.encoding, TextEncoding::Utf16Le);
        EXPECT_EQ(d.lineEnding, LineEnding::Cr);
        EXPECT_EQ(d.textForEdit, sample);
    }

    // Round-trip UTF-16 BE
    {
        std::wstring sample = L"UTF-16 BE \u03A9\r\nLine 2";
        auto bytes = EncodeText(sample, TextEncoding::Utf16Be, LineEnding::CrLf);
        EXPECT_TRUE(bytes.size() >= 2 && bytes[0] == 0xFE && bytes[1] == 0xFF);
        auto d = DecodeBuffer(bytes.data(), bytes.size());
        EXPECT_EQ(d.encoding, TextEncoding::Utf16Be);
        EXPECT_EQ(d.textForEdit, sample);
    }

    // Invalid UTF-8 bytes fall back to ANSI cleanly
    {
        const uint8_t invalidUtf8[] = { 'H', 'i', ' ', 0xE9, '!', '\r', '\n' };
        auto d = DecodeBuffer(invalidUtf8, sizeof(invalidUtf8));
        EXPECT_EQ(d.encoding, TextEncoding::Ansi);
        EXPECT_TRUE(!d.textForEdit.empty());
    }

    // Embedded NUL bytes do not truncate text
    {
        const uint8_t withNull[] = { 'A', 'B', 0x00, 'C', 'D' };
        auto d = DecodeBuffer(withNull, sizeof(withNull));
        EXPECT_TRUE(d.hadNullBytes);
        EXPECT_EQ(d.textForEdit, L"AB CD");
    }
}

void TestSearchAndReplace() {
    std::wstring doc = L"Alpha beta ALPHA gamma alpha";

    // Case-insensitive down
    auto r1 = FindTextInString(doc, L"alpha", 0, 0, true, false, false);
    EXPECT_TRUE(r1.has_value() && r1->pos == 0 && r1->len == 5);

    auto r2 = FindTextInString(doc, L"alpha", 0, 5, true, false, false);
    EXPECT_TRUE(r2.has_value() && r2->pos == 11);

    // Case-sensitive down
    auto r3 = FindTextInString(doc, L"ALPHA", 0, 0, true, true, false);
    EXPECT_TRUE(r3.has_value() && r3->pos == 11);

    // Wrap around OFF at end -> not found
    auto r4 = FindTextInString(doc, L"alpha", 23, 28, true, false, false);
    EXPECT_TRUE(!r4.has_value());

    // Wrap around ON at end -> wraps to 0
    auto r5 = FindTextInString(doc, L"alpha", 23, 28, true, false, true);
    EXPECT_TRUE(r5.has_value() && r5->pos == 0);

    // Search UP from middle
    auto r6 = FindTextInString(doc, L"alpha", 23, 28, false, false, false);
    EXPECT_TRUE(r6.has_value() && r6->pos == 11);

    // Search UP with wrap from start
    auto r7 = FindTextInString(doc, L"alpha", 0, 5, false, false, true);
    EXPECT_TRUE(r7.has_value() && r7->pos == 23);

    // Unicode case-insensitive Find & Replace All (Latin accents, Greek, Cyrillic)
    {
        std::wstring uni = L"CAF\u00C9 \u041C\u0418\u0420 \u03A9\u039C";
        EXPECT_TRUE(FindTextInString(uni, L"caf\u00E9", 0, 0, true, false, false).has_value());
        EXPECT_TRUE(!FindTextInString(uni, L"caf\u00E9", 0, 0, true, true, false).has_value());
        EXPECT_TRUE(FindTextInString(uni, L"\u03C9\u03BC", 0, 0, true, false, false).has_value());
        EXPECT_EQ(ReplaceAllInString(uni, L"\u043C\u0438\u0440", L"world", false), 1u);
        EXPECT_EQ(uni, L"CAF\u00C9 world \u03A9\u039C");
    }

    // Replace All case-insensitive
    std::wstring copy = doc;
    size_t count = ReplaceAllInString(copy, L"alpha", L"X", false);
    EXPECT_EQ(count, 3u);
    EXPECT_EQ(copy, L"X beta X gamma X");

    // Replace All case-sensitive
    std::wstring copy2 = doc;
    size_t count2 = ReplaceAllInString(copy2, L"ALPHA", L"BIG", true);
    EXPECT_EQ(count2, 1u);
    EXPECT_EQ(copy2, L"Alpha beta BIG gamma alpha");
}

void TestHeaderFooterAndDotLog() {
    auto h1 = FormatHeaderFooter(L"&f", L"notes.txt", 3, L"12/18/2026", L"8:15 PM");
    EXPECT_EQ(h1.center, L"notes.txt");
    EXPECT_TRUE(h1.left.empty() && h1.right.empty());

    auto h2 = FormatHeaderFooter(L"&l&d &t&c&f&rPage &p && Done", L"diary.txt", 2, L"2026-12-18", L"20:15");
    EXPECT_EQ(h2.left, L"2026-12-18 20:15");
    EXPECT_EQ(h2.center, L"diary.txt");
    EXPECT_EQ(h2.right, L"Page 2 & Done");

    EXPECT_TRUE(ShouldAppendDotLogTimestamp(L".LOG"));
    EXPECT_TRUE(ShouldAppendDotLogTimestamp(L".LOG\r\nentry 1"));
    EXPECT_TRUE(ShouldAppendDotLogTimestamp(L".LOG\nentry 1"));
    EXPECT_TRUE(!ShouldAppendDotLogTimestamp(L".LOGFILE"));
    EXPECT_TRUE(!ShouldAppendDotLogTimestamp(L" .LOG"));
    EXPECT_TRUE(!ShouldAppendDotLogTimestamp(L".log"));
}

void TestLiveWin32EditAndFileRoundTrip() {
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"NotepadClassicTestHost";
    RegisterClassW(&wc);

    AppState app;
    app.hInstance = wc.hInstance;
    app.hMainWnd = CreateWindowExW(0, wc.lpszClassName, L"TestHost", WS_OVERLAPPEDWINDOW, 0, 0, 420, 320, nullptr, nullptr, wc.hInstance, nullptr);
    EXPECT_TRUE(app.hMainWnd != nullptr);

    EXPECT_TRUE(CreateOrRecreateEditControl(app, false));
    EXPECT_TRUE(app.hEdit != nullptr);

    // 1. Verify > 30KB limit removed (test 120,000 chars)
    std::wstring big(120000, L'A');
    SetEditTextClean(app, big);
    EXPECT_EQ(GetEditText(app.hEdit).size(), 120000u);

    // 2. Verify line/col & GoTo with Word Wrap OFF
    SetEditTextClean(app, L"Line one\r\nLine two\r\nLine three");
    EXPECT_EQ(GetLogicalLineCount(app), 3);
    EXPECT_TRUE(GoToLogicalLine(app, 2));
    int ln = 0, col = 0;
    GetCaretLineCol(app, ln, col);
    EXPECT_EQ(ln, 2);
    EXPECT_EQ(col, 1);

    // 3. Verify Word Wrap toggle preserves text, selection, and modified flag
    SendMessageW(app.hEdit, EM_SETSEL, 10, 14);
    SendMessageW(app.hEdit, EM_SETMODIFY, TRUE, 0);
    app.modified = true;
    ToggleWordWrap(app);
    EXPECT_TRUE(app.settings.wordWrap);
    EXPECT_EQ(GetEditText(app.hEdit), L"Line one\r\nLine two\r\nLine three");
    EXPECT_TRUE(app.modified);
    DWORD s0 = 0, s1 = 0;
    SendMessageW(app.hEdit, EM_GETSEL, reinterpret_cast<WPARAM>(&s0), reinterpret_cast<LPARAM>(&s1));
    EXPECT_EQ(s0, 10u);
    EXPECT_EQ(s1, 14u);

    // Verify logical Ln/Col still works accurately with Word Wrap ON
    GetCaretLineCol(app, ln, col);
    EXPECT_EQ(ln, 2);
    EXPECT_EQ(col, 5);

    // 4. Temp file load/save & .LOG auto-append round-trip
    wchar_t tempDir[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tempDir);
    std::wstring tempFile = std::wstring(tempDir) + L"notepadclassic_test_doc.txt";
    std::wstring logFile = std::wstring(tempDir) + L"notepadclassic_test_dotlog.txt";

    // Save UTF-8 with Unix LF
    app.filePath = tempFile;
    app.encoding = TextEncoding::Utf8;
    app.lineEnding = LineEnding::Lf;
    SetEditTextClean(app, L"Hello Classic\r\nPlain text only \u2605");
    EXPECT_TRUE(SaveCurrentFile(app));

    // Reload and confirm encoding + LF preserved
    SetEditTextClean(app, L"");
    app.filePath.clear();
    EXPECT_TRUE(LoadFileIntoEditor(app, tempFile, ForcedEncoding::Auto, false));
    EXPECT_EQ(app.encoding, TextEncoding::Utf8);
    EXPECT_EQ(app.lineEnding, LineEnding::Lf);
    EXPECT_EQ(GetEditText(app.hEdit), L"Hello Classic\r\nPlain text only \u2605");

    // Overwrite a HIDDEN file with shorter content: must succeed, truncate cleanly, and keep HIDDEN attribute
    EXPECT_TRUE(SetFileAttributesW(tempFile.c_str(), FILE_ATTRIBUTE_HIDDEN) != 0);
    app.filePath = tempFile;
    SetEditTextClean(app, L"Short");
    EXPECT_TRUE(SaveCurrentFile(app));
    EXPECT_TRUE((GetFileAttributesW(tempFile.c_str()) & FILE_ATTRIBUTE_HIDDEN) != 0);
    EXPECT_TRUE(LoadFileIntoEditor(app, tempFile, ForcedEncoding::Auto, false));
    EXPECT_EQ(GetEditText(app.hEdit), L"Short");

    // Verify exact 4-byte ".LOG" file opens as UTF-8 and auto-appends timestamp
    {
        std::wstring tinyLogFile = std::wstring(tempDir) + L"notepadclassic_test_tinylog.txt";
        app.filePath = tinyLogFile;
        app.encoding = TextEncoding::Utf8;
        app.lineEnding = LineEnding::CrLf;
        SetEditTextClean(app, L".LOG");
        EXPECT_TRUE(SaveCurrentFile(app));
        EXPECT_TRUE(LoadFileIntoEditor(app, tinyLogFile, ForcedEncoding::Auto, false));
        EXPECT_EQ(app.encoding, TextEncoding::Utf8);
        EXPECT_TRUE(app.modified);
        EXPECT_TRUE(GetEditText(app.hEdit).rfind(L".LOG\r\n", 0) == 0);
        DeleteFileW(tinyLogFile.c_str());
    }

    // Verify INI outer-quote wrapping preserves quoted registry command lines via Win32 INI APIs
    {
        std::wstring iniFile = std::wstring(tempDir) + L"notepadclassic_test_backup.ini";
        DeleteFileW(iniFile.c_str());
        std::wstring origCmd = L"\"C:\\Program Files\\Custom Editor\\edit.exe\" \"%1\"";
        WritePrivateProfileStringW(L"TxtLegacy", L"OpenCommand", (L"\"" + origCmd + L"\"").c_str(), iniFile.c_str());
        wchar_t buf[1024]{};
        GetPrivateProfileStringW(L"TxtLegacy", L"OpenCommand", L"", buf, ARRAYSIZE(buf), iniFile.c_str());
        EXPECT_EQ(std::wstring(buf), origCmd);
        DeleteFileW(iniFile.c_str());
    }

    // Save & reload a .LOG file -> must auto-append timestamp and mark modified
    app.filePath = logFile;
    app.lineEnding = LineEnding::CrLf;
    SetEditTextClean(app, L".LOG\r\nFirst entry");
    EXPECT_TRUE(SaveCurrentFile(app));

    EXPECT_TRUE(LoadFileIntoEditor(app, logFile, ForcedEncoding::Auto, false));
    EXPECT_TRUE(app.modified);
    std::wstring afterLog = GetEditText(app.hEdit);
    EXPECT_TRUE(afterLog.size() > std::wstring(L".LOG\r\nFirst entry\r\n").size());

    DeleteFileW(tempFile.c_str());
    DeleteFileW(logFile.c_str());
    DestroyWindow(app.hMainWnd);
}

} // namespace

int main() {
    TestCommandLineParsing();
    TestEncodingsAndLineEndings();
    TestSearchAndReplace();
    TestHeaderFooterAndDotLog();
    TestLiveWin32EditAndFileRoundTrip();

    std::cout << "Notepad Classic tests: " << g_passed << " passed, " << g_failed << " failed.\n";
    return g_failed == 0 ? 0 : 1;
}
