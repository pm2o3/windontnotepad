#pragma once

#include <string>

namespace nc {

enum class ForcedEncoding {
    Auto = 0,
    Ansi,
    Utf16Le,
};

enum class LaunchMode {
    Edit = 0,
    PrintDefault,   // /P <file>
    PrintTo,        // /PT <file> [printer] [driver] [port]
};

struct CommandLineArgs {
    bool viaIfeo = false;
    LaunchMode mode = LaunchMode::Edit;
    ForcedEncoding forcedEncoding = ForcedEncoding::Auto;
    std::wstring filePath;
    std::wstring printerName;
    std::wstring driverName;
    std::wstring portName;
};

// Parses a raw Windows command line (like GetCommandLineW()).
// Handles:
//   - Our own argv[0] (quoted or unquoted)
//   - Optional --ifeo <intercepted_notepad_exe> prefix injected by IFEO Debugger
//   - Classic Notepad switches: /A, /W, /P, /PT (case-insensitive)
//   - Quoted file paths AND unquoted file paths containing spaces
CommandLineArgs ParseCommandLine(const std::wstring& rawCmdLine);

} // namespace nc
