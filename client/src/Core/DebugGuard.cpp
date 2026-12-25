#include "DebugGuard.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <cwchar>
#include <string>
#endif

namespace klyro
{
#ifdef _WIN32
namespace
{
const wchar_t* const kCommonDebuggerNames[] = {
    L"x64dbg.exe",
    L"x32dbg.exe",
    L"x96dbg.exe",
    L"CheatEngine.exe",
    L"cheatengine-x86_64.exe",
    L"cheatengine-x86_64-SSE4-AVX2.exe",
    L"cheatengine-i386.exe",
    L"ida.exe",
    L"ida64.exe",
    L"idaq.exe",
    L"idaq64.exe",
    L"windbg.exe",
    L"windbgx.exe",
    L"kd.exe",
    L"cdb.exe",
    L"ntsd.exe",
    L"DbgX.Shell.exe",
    L"ollydbg.exe",
    L"ImmunityDebugger.exe",
};

std::wstring AttachedDebuggerReason()
{
    if (IsDebuggerPresent())
    {
        return L"A debugger is attached to this process.";
    }
    BOOL remoteDebugger = FALSE;
    if (CheckRemoteDebuggerPresent(GetCurrentProcess(), &remoteDebugger)
        && remoteDebugger != FALSE)
    {
        return L"A debugger is attached to this process.";
    }
    return {};
}

std::wstring RunningDebuggerReason()
{
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
    {
        return {};
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    std::wstring found;
    if (Process32FirstW(snapshot, &entry) != FALSE)
    {
        do
        {
            if (entry.th32ProcessID == GetCurrentProcessId())
            {
                continue;
            }
            for (const wchar_t* name : kCommonDebuggerNames)
            {
                if (_wcsicmp(entry.szExeFile, name) == 0)
                {
                    found = entry.szExeFile;
                    break;
                }
            }
            if (!found.empty())
            {
                break;
            }
        } while (Process32NextW(snapshot, &entry) != FALSE);
    }
    CloseHandle(snapshot);
    if (found.empty())
    {
        return {};
    }
    return L"The debugger program \"" + found + L"\" is running. Close it to run Klyro.";
}
}

std::wstring DebugGuard::CheckNow()
{
    std::wstring reason = AttachedDebuggerReason();
    if (!reason.empty())
    {
        return reason;
    }
    return RunningDebuggerReason();
}
#else
std::wstring DebugGuard::CheckNow()
{
    return {};
}
#endif
}
