#pragma once

#include "../common/cmdline.h"

#include <cstdint>
#include <string>
#include <vector>

namespace nc {

enum class TextEncoding {
    Utf8 = 0,
    Utf8Bom,
    Utf16Le,
    Utf16Be,
    Ansi,
};

enum class LineEnding {
    CrLf = 0, // Windows (CRLF)
    Lf,       // Unix (LF)
    Cr,       // Macintosh (CR)
};

struct DecodedDocument {
    std::wstring textForEdit; // Normalized to CRLF for Win32 EDIT control, NULs replaced with spaces
    TextEncoding encoding = TextEncoding::Utf8;
    LineEnding lineEnding = LineEnding::CrLf;
    bool hadNullBytes = false;
};

// Converts any mix of CRLF, LF, and CR into CRLF for Win32 EDIT control display/paste.
std::wstring NormalizeLineEndingsForEdit(const std::wstring& input);

// Converts CRLF-normalized text from the Win32 EDIT control to the desired output line ending.
std::wstring ConvertLineEndingsFromEdit(const std::wstring& editText, LineEnding target);

// Detects encoding & line endings and decodes raw file bytes into edit-ready UTF-16 text.
DecodedDocument DecodeBuffer(const uint8_t* data, size_t size, ForcedEncoding forced = ForcedEncoding::Auto);

// Decodes raw file bytes using an explicitly requested encoding (e.g. from Open dialog dropdown).
DecodedDocument DecodeBufferAs(const uint8_t* data, size_t size, TextEncoding explicitEncoding);

// Encodes edit-ready UTF-16 text into raw file bytes using the chosen encoding and line ending.
std::vector<uint8_t> EncodeText(const std::wstring& editText, TextEncoding encoding, LineEnding lineEnding);

// Returns true if saving as ANSI would drop or alter characters unsupported by CP_ACP.
bool AnsiEncodingLosesText(const std::wstring& editText);

const wchar_t* EncodingDisplayName(TextEncoding enc);
const wchar_t* LineEndingDisplayName(LineEnding le);

} // namespace nc
