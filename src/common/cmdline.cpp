#include "cmdline.h"

#include <cwctype>

namespace nc {

namespace {

bool IsSpace(wchar_t ch) {
    return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n';
}

bool EqualsIgnoreCase(const std::wstring& a, const wchar_t* b) {
    size_t i = 0;
    while (i < a.size() && b[i] != L'\0') {
        if (std::towlower(a[i]) != std::towlower(b[i])) {
            return false;
        }
        ++i;
    }
    return i == a.size() && b[i] == L'\0';
}

void SkipSpaces(const std::wstring& s, size_t& pos) {
    while (pos < s.size() && IsSpace(s[pos])) {
        ++pos;
    }
}

// Reads one token (either "..." or whitespace-delimited).
std::wstring ReadToken(const std::wstring& s, size_t& pos) {
    SkipSpaces(s, pos);
    if (pos >= s.size()) {
        return {};
    }

    std::wstring out;
    if (s[pos] == L'"') {
        ++pos; // opening quote
        while (pos < s.size() && s[pos] != L'"') {
            out.push_back(s[pos++]);
        }
        if (pos < s.size() && s[pos] == L'"') {
            ++pos; // closing quote
        }
        return out;
    }

    while (pos < s.size() && !IsSpace(s[pos])) {
        out.push_back(s[pos++]);
    }
    return out;
}

// Trims leading/trailing whitespace and matching outer quotes if any.
std::wstring ReadRemainderAsPath(const std::wstring& s, size_t pos) {
    SkipSpaces(s, pos);
    if (pos >= s.size()) {
        return {};
    }

    size_t end = s.size();
    while (end > pos && IsSpace(s[end - 1])) {
        --end;
    }

    std::wstring rem = s.substr(pos, end - pos);
    if (rem.size() >= 2 && rem.front() == L'"' && rem.back() == L'"') {
        // Only strip outer quotes if there are no interior quotes separating multiple args
        if (rem.find(L'"', 1) == rem.size() - 1) {
            return rem.substr(1, rem.size() - 2);
        }
        // Multiple quoted tokens (rare): take first quoted token
        size_t qpos = 0;
        return ReadToken(rem, qpos);
    }
    return rem;
}

} // namespace

CommandLineArgs ParseCommandLine(const std::wstring& rawCmdLine) {
    CommandLineArgs result;
    size_t pos = 0;

    // 1. Skip argv[0] (NotepadClassic.exe)
    (void)ReadToken(rawCmdLine, pos);
    SkipSpaces(rawCmdLine, pos);

    // 2. Check for --ifeo prefix injected by Image File Execution Options Debugger
    {
        size_t saved = pos;
        std::wstring tok = ReadToken(rawCmdLine, pos);
        if (EqualsIgnoreCase(tok, L"--ifeo")) {
            result.viaIfeo = true;
            // Consume the intercepted target executable path (e.g., C:\Windows\System32\notepad.exe)
            (void)ReadToken(rawCmdLine, pos);
            SkipSpaces(rawCmdLine, pos);
        } else {
            pos = saved;
        }
    }

    // 3. Parse classic Notepad switches (/A, /W, /P, /PT) before the filename
    while (pos < rawCmdLine.size()) {
        SkipSpaces(rawCmdLine, pos);
        if (pos >= rawCmdLine.size()) {
            break;
        }

        // Only treat tokens starting with '/' as switches (Windows paths don't start with '/')
        if (rawCmdLine[pos] != L'/') {
            break;
        }

        size_t saved = pos;
        std::wstring sw = ReadToken(rawCmdLine, pos);
        if (EqualsIgnoreCase(sw, L"/a")) {
            result.forcedEncoding = ForcedEncoding::Ansi;
        } else if (EqualsIgnoreCase(sw, L"/w")) {
            result.forcedEncoding = ForcedEncoding::Utf16Le;
        } else if (EqualsIgnoreCase(sw, L"/p")) {
            result.mode = LaunchMode::PrintDefault;
        } else if (EqualsIgnoreCase(sw, L"/pt")) {
            result.mode = LaunchMode::PrintTo;
            result.filePath = ReadToken(rawCmdLine, pos);
            result.printerName = ReadToken(rawCmdLine, pos);
            result.driverName = ReadToken(rawCmdLine, pos);
            result.portName = ReadToken(rawCmdLine, pos);
            return result;
        } else {
            // Unknown switch; stop switch parsing so we don't eat unexpected args
            pos = saved;
            break;
        }
    }

    // 4. Everything remaining is the file path (supports unquoted paths with spaces!)
    result.filePath = ReadRemainderAsPath(rawCmdLine, pos);
    return result;
}

} // namespace nc
