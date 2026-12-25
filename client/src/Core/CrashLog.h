#pragma once

#include <string>

namespace klyro
{
// Saves the last error and crash reports to %APPDATA%\Klyro\crash.log on Windows.
namespace CrashLog
{
void InstallHandler();
std::wstring FilePath();
void WriteError(const wchar_t* context, const std::wstring& message);
void WriteError(const wchar_t* context, const char* message);
}
}
