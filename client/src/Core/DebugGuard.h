#pragma once

#include <string>

namespace klyro
{
// Stops klyro-client when another debugger is attached to it or when a common
// debugger program is running. Runs only on Windows; other platforms pass.
class DebugGuard
{
public:
    // Returns an empty string when the client may run. Otherwise, returns the
    // reason a debugger was found.
    static std::wstring CheckNow();
};
}
