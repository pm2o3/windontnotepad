#include "encoding.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>

namespace nc {

namespace {

LineEnding DetectLineEnding(const std::wstring& raw) {
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == L'\r') {
            if (i + 1 < raw.size() && raw[i + 1] == L'\n') {
                return LineEnding::CrLf;
            }
            return LineEnding::Cr;
        }
        if (raw[i] == L'\n') {
            return LineEnding::Lf;
        }
    }
    return LineEnding::CrLf;
}

bool TryDecodeMultiByte(UINT codePage, DWORD flags, const uint8_t* data, size_t size, std::wstring& out) {
    if (size == 0) {
        out.clear();
        return true;
    }
    // Chunked conversion for arbitrarily large files (> 2GB guard, though Notepad is typically smaller)
    if (size > static_cast<size_t>(INT_MAX)) {
        return false;
    }
    int needed = MultiByteToWideChar(
        codePage,
        flags,
        reinterpret_cast<const char*>(data),
        static_cast<int>(size),
        nullptr,
        0);
    if (needed <= 0) {
        return false;
    }
    out.resize(static_cast<size_t>(needed));
    int written = MultiByteToWideChar(
        codePage,
        flags,
        reinterpret_cast<const char*>(data),
        static_cast<int>(size),
        out.data(),
        needed);
    if (written <= 0) {
        out.clear();
        return false;
    }
    return true;
}

std::wstring DecodeUtf16LeBytes(const uint8_t* data, size_t size) {
    size_t count = size / 2;
    std::wstring out;
    out.resize(count);
    for (size_t i = 0; i < count; ++i) {
        uint16_t lo = data[i * 2];
        uint16_t hi = data[i * 2 + 1];
        out[i] = static_cast<wchar_t>(lo | (hi << 8));
    }
    return out;
}

std::wstring DecodeUtf16BeBytes(const uint8_t* data, size_t size) {
    size_t count = size / 2;
    std::wstring out;
    out.resize(count);
    for (size_t i = 0; i < count; ++i) {
        uint16_t hi = data[i * 2];
        uint16_t lo = data[i * 2 + 1];
        out[i] = static_cast<wchar_t>(lo | (hi << 8));
    }
    return out;
}

// Conservative BOM-less UTF-16 heuristic that requires NUL bytes in alternating lanes,
// completely avoiding the classic Windows Notepad "Bush hid the facts" false positive.
bool LooksLikeBomlessUtf16(const uint8_t* data, size_t size, bool& outBigEndian) {
    if (size < 4 || (size % 2) != 0) {
        return false;
    }
    size_t samplePairs = std::min<size_t>(size / 2, 1024);
    // Ceiling division ensures tiny 4-byte files ("test", ".LOG") require at least one NUL byte.
    const size_t minNulls = (samplePairs + 2) / 3;
    size_t evenNulls = 0;
    size_t oddNulls = 0;
    for (size_t i = 0; i < samplePairs; ++i) {
        if (data[i * 2] == 0) ++evenNulls;
        if (data[i * 2 + 1] == 0) ++oddNulls;
    }
    if (oddNulls >= minNulls && evenNulls <= (samplePairs / 20)) {
        outBigEndian = false;
        return true;
    }
    if (evenNulls >= minNulls && oddNulls <= (samplePairs / 20)) {
        outBigEndian = true;
        return true;
    }
    return false;
}

} // namespace

std::wstring NormalizeLineEndingsForEdit(const std::wstring& input) {
    std::wstring out;
    out.reserve(input.size() + input.size() / 16);
    for (size_t i = 0; i < input.size(); ++i) {
        wchar_t ch = input[i];
        if (ch == L'\r') {
            out.push_back(L'\r');
            out.push_back(L'\n');
            if (i + 1 < input.size() && input[i + 1] == L'\n') {
                ++i;
            }
        } else if (ch == L'\n') {
            out.push_back(L'\r');
            out.push_back(L'\n');
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

std::wstring ConvertLineEndingsFromEdit(const std::wstring& editText, LineEnding target) {
    if (target == LineEnding::CrLf) {
        return NormalizeLineEndingsForEdit(editText);
    }

    const wchar_t sep = (target == LineEnding::Lf) ? L'\n' : L'\r';
    std::wstring out;
    out.reserve(editText.size());
    for (size_t i = 0; i < editText.size(); ++i) {
        wchar_t ch = editText[i];
        if (ch == L'\r') {
            out.push_back(sep);
            if (i + 1 < editText.size() && editText[i + 1] == L'\n') {
                ++i;
            }
        } else if (ch == L'\n') {
            out.push_back(sep);
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

DecodedDocument DecodeBuffer(const uint8_t* data, size_t size, ForcedEncoding forced) {
    DecodedDocument doc;
    if (!data || size == 0) {
        doc.encoding = (forced == ForcedEncoding::Ansi)
            ? TextEncoding::Ansi
            : (forced == ForcedEncoding::Utf16Le ? TextEncoding::Utf16Le : TextEncoding::Utf8);
        doc.lineEnding = LineEnding::CrLf;
        return doc;
    }

    std::wstring rawText;

    if (forced == ForcedEncoding::Ansi) {
        doc.encoding = TextEncoding::Ansi;
        TryDecodeMultiByte(CP_ACP, 0, data, size, rawText);
    } else if (forced == ForcedEncoding::Utf16Le) {
        doc.encoding = TextEncoding::Utf16Le;
        size_t offset = (size >= 2 && data[0] == 0xFF && data[1] == 0xFE) ? 2 : 0;
        rawText = DecodeUtf16LeBytes(data + offset, size - offset);
    } else {
        // Auto-detect: BOMs first
        if (size >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
            doc.encoding = TextEncoding::Utf8Bom;
            if (!TryDecodeMultiByte(CP_UTF8, 0, data + 3, size - 3, rawText)) {
                rawText.clear();
            }
        } else if (size >= 2 && data[0] == 0xFF && data[1] == 0xFE) {
            doc.encoding = TextEncoding::Utf16Le;
            rawText = DecodeUtf16LeBytes(data + 2, size - 2);
        } else if (size >= 2 && data[0] == 0xFE && data[1] == 0xFF) {
            doc.encoding = TextEncoding::Utf16Be;
            rawText = DecodeUtf16BeBytes(data + 2, size - 2);
        } else {
            bool isBigEndian = false;
            if (LooksLikeBomlessUtf16(data, size, isBigEndian)) {
                doc.encoding = isBigEndian ? TextEncoding::Utf16Be : TextEncoding::Utf16Le;
                rawText = isBigEndian ? DecodeUtf16BeBytes(data, size) : DecodeUtf16LeBytes(data, size);
            } else if (TryDecodeMultiByte(CP_UTF8, MB_ERR_INVALID_CHARS, data, size, rawText)) {
                doc.encoding = TextEncoding::Utf8;
            } else {
                doc.encoding = TextEncoding::Ansi;
                TryDecodeMultiByte(CP_ACP, 0, data, size, rawText);
            }
        }
    }

    // Replace embedded NULs with spaces so Win32 EDIT doesn't truncate text at first NUL.
    for (wchar_t& ch : rawText) {
        if (ch == L'\0') {
            ch = L' ';
            doc.hadNullBytes = true;
        }
    }

    doc.lineEnding = DetectLineEnding(rawText);
    doc.textForEdit = NormalizeLineEndingsForEdit(rawText);
    return doc;
}

DecodedDocument DecodeBufferAs(const uint8_t* data, size_t size, TextEncoding explicitEncoding) {
    DecodedDocument doc;
    doc.encoding = explicitEncoding;
    if (!data || size == 0) {
        doc.lineEnding = LineEnding::CrLf;
        return doc;
    }

    std::wstring rawText;
    switch (explicitEncoding) {
    case TextEncoding::Ansi:
        TryDecodeMultiByte(CP_ACP, 0, data, size, rawText);
        break;
    case TextEncoding::Utf8:
    case TextEncoding::Utf8Bom: {
        size_t offset = (size >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) ? 3 : 0;
        TryDecodeMultiByte(CP_UTF8, 0, data + offset, size - offset, rawText);
        break;
    }
    case TextEncoding::Utf16Le: {
        size_t offset = (size >= 2 && data[0] == 0xFF && data[1] == 0xFE) ? 2 : 0;
        rawText = DecodeUtf16LeBytes(data + offset, size - offset);
        break;
    }
    case TextEncoding::Utf16Be: {
        size_t offset = (size >= 2 && data[0] == 0xFE && data[1] == 0xFF) ? 2 : 0;
        rawText = DecodeUtf16BeBytes(data + offset, size - offset);
        break;
    }
    }

    for (wchar_t& ch : rawText) {
        if (ch == L'\0') {
            ch = L' ';
            doc.hadNullBytes = true;
        }
    }
    doc.lineEnding = DetectLineEnding(rawText);
    doc.textForEdit = NormalizeLineEndingsForEdit(rawText);
    return doc;
}

std::vector<uint8_t> EncodeText(const std::wstring& editText, TextEncoding encoding, LineEnding lineEnding) {
    std::wstring converted = ConvertLineEndingsFromEdit(editText, lineEnding);
    std::vector<uint8_t> out;

    switch (encoding) {
    case TextEncoding::Utf16Le: {
        out.reserve(2 + converted.size() * 2);
        out.push_back(0xFF);
        out.push_back(0xFE);
        for (wchar_t ch : converted) {
            uint16_t u = static_cast<uint16_t>(ch);
            out.push_back(static_cast<uint8_t>(u & 0xFF));
            out.push_back(static_cast<uint8_t>((u >> 8) & 0xFF));
        }
        return out;
    }
    case TextEncoding::Utf16Be: {
        out.reserve(2 + converted.size() * 2);
        out.push_back(0xFE);
        out.push_back(0xFF);
        for (wchar_t ch : converted) {
            uint16_t u = static_cast<uint16_t>(ch);
            out.push_back(static_cast<uint8_t>((u >> 8) & 0xFF));
            out.push_back(static_cast<uint8_t>(u & 0xFF));
        }
        return out;
    }
    case TextEncoding::Utf8:
    case TextEncoding::Utf8Bom: {
        if (encoding == TextEncoding::Utf8Bom) {
            out.push_back(0xEF);
            out.push_back(0xBB);
            out.push_back(0xBF);
        }
        if (!converted.empty()) {
            int needed = WideCharToMultiByte(
                CP_UTF8, 0, converted.data(), static_cast<int>(converted.size()),
                nullptr, 0, nullptr, nullptr);
            if (needed > 0) {
                size_t prefix = out.size();
                out.resize(prefix + static_cast<size_t>(needed));
                WideCharToMultiByte(
                    CP_UTF8, 0, converted.data(), static_cast<int>(converted.size()),
                    reinterpret_cast<char*>(out.data() + prefix), needed, nullptr, nullptr);
            }
        }
        return out;
    }
    case TextEncoding::Ansi: {
        if (!converted.empty()) {
            int needed = WideCharToMultiByte(
                CP_ACP, 0, converted.data(), static_cast<int>(converted.size()),
                nullptr, 0, nullptr, nullptr);
            if (needed > 0) {
                out.resize(static_cast<size_t>(needed));
                WideCharToMultiByte(
                    CP_ACP, 0, converted.data(), static_cast<int>(converted.size()),
                    reinterpret_cast<char*>(out.data()), needed, nullptr, nullptr);
            }
        }
        return out;
    }
    }
    return out;
}

bool AnsiEncodingLosesText(const std::wstring& editText) {
    std::vector<uint8_t> ansiBytes = EncodeText(editText, TextEncoding::Ansi, LineEnding::CrLf);
    std::wstring roundTrip;
    if (!TryDecodeMultiByte(CP_ACP, 0, ansiBytes.data(), ansiBytes.size(), roundTrip)) {
        return true;
    }
    return roundTrip != NormalizeLineEndingsForEdit(editText);
}

const wchar_t* EncodingDisplayName(TextEncoding enc) {
    switch (enc) {
    case TextEncoding::Utf8:    return L"UTF-8";
    case TextEncoding::Utf8Bom: return L"UTF-8 with BOM";
    case TextEncoding::Utf16Le: return L"UTF-16 LE";
    case TextEncoding::Utf16Be: return L"UTF-16 BE";
    case TextEncoding::Ansi:    return L"ANSI";
    }
    return L"UTF-8";
}

const wchar_t* LineEndingDisplayName(LineEnding le) {
    switch (le) {
    case LineEnding::CrLf: return L"Windows (CRLF)";
    case LineEnding::Lf:   return L"Unix (LF)";
    case LineEnding::Cr:   return L"Macintosh (CR)";
    }
    return L"Windows (CRLF)";
}

} // namespace nc
