#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <set>
#include <string>
#include <vector>
#include "resource.h"
#include "KlyroVersion.h"

namespace fs = std::filesystem;

namespace
{
constexpr int kInstallButton = 1001;
constexpr int kBrowseButton = 1002;
constexpr int kInstallPath = 1003;
constexpr int kDesktopShortcut = 1004;
constexpr int kLaunchClient = 1005;
constexpr int kStatusLabel = 1006;
constexpr int kProgressBar = 1007;
constexpr int kUpdateLaunchButton = 1008;
constexpr UINT kInstallUpdateMessage = WM_APP + 1;
constexpr int kSidebarWidth = 240;
// Matches the palette in client/src/UI/UiKit.h.
constexpr COLORREF kPanelColor = RGB(19, 23, 31);
constexpr COLORREF kWindowColor = RGB(9, 11, 16);
constexpr COLORREF kSidebarColor = RGB(11, 14, 19);
constexpr COLORREF kFieldColor = RGB(12, 15, 21);
constexpr COLORREF kTextColor = RGB(237, 242, 250);
constexpr COLORREF kSoftTextColor = RGB(189, 199, 217);
constexpr COLORREF kMutedColor = RGB(133, 148, 173);
constexpr COLORREF kFaintColor = RGB(92, 105, 128);
constexpr COLORREF kBorderColor = RGB(34, 41, 55);
constexpr COLORREF kBorderSoftColor = RGB(26, 31, 42);
constexpr COLORREF kSurfaceRaisedColor = RGB(26, 31, 40);
constexpr COLORREF kSurfaceHoverColor = RGB(33, 39, 51);
constexpr COLORREF kAccentColor = RGB(82, 139, 255);
constexpr COLORREF kAccentHoverColor = RGB(107, 159, 255);

struct PayloadFile
{
    std::wstring relativePath;
    const BYTE* data;
    std::size_t size;
};

HWND g_window = nullptr;
HWND g_pathInput = nullptr;
HWND g_pathLabel = nullptr;
HWND g_subtitleLabel = nullptr;
HWND g_statusLabel = nullptr;
HWND g_progressBar = nullptr;
HFONT g_titleFont = nullptr;
HFONT g_bodyFont = nullptr;
HFONT g_smallFont = nullptr;
HBRUSH g_windowBrush = nullptr;
HBRUSH g_panelBrush = nullptr;
HBRUSH g_sidebarBrush = nullptr;
HBRUSH g_fieldBrush = nullptr;
HBRUSH g_borderBrush = nullptr;
bool g_updateMode = false;
bool g_busy = false;
bool g_desktopShortcut = true;
bool g_launchClient = true;
bool g_pathFocused = false;
int g_progress = 0;
fs::path g_updateInstallPath;

int RunInstaller(HINSTANCE instance, int showCommand);

std::wstring ErrorMessage(const std::wstring& operation, DWORD error = GetLastError())
{
    wchar_t* systemMessage = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, error, 0, reinterpret_cast<LPWSTR>(&systemMessage), 0, nullptr);
    std::wstring message = operation;
    if (length != 0 && systemMessage != nullptr)
    {
        message += L"\n\n";
        message.append(systemMessage, length);
        LocalFree(systemMessage);
    }
    else
    {
        message += L" (error ";
        message += std::to_wstring(error);
        message += L")";
    }
    return message;
}

void ScheduleTemporaryUpdateInstallerCleanup()
{
    if (!g_updateMode)
        return;

    wchar_t executablePath[MAX_PATH]{};
    const DWORD executableLength =
        GetModuleFileNameW(nullptr, executablePath, MAX_PATH);
    if (executableLength == 0 || executableLength >= MAX_PATH)
        return;

    const fs::path executable(executablePath);
    if (CompareStringOrdinal(executable.filename().c_str(), -1,
            L"Klyro-Setup.exe", -1, TRUE) != CSTR_EQUAL)
    {
        return;
    }

    const fs::path directory = executable.parent_path();
    const std::wstring directoryName = directory.filename().native();
    if (directoryName.size() != 11 ||
        CompareStringOrdinal(directoryName.c_str(), 3, L"Kly", 3, TRUE) != CSTR_EQUAL ||
        CompareStringOrdinal(directoryName.c_str() + 7, 4, L".tmp", 4, TRUE) != CSTR_EQUAL)
    {
        return;
    }
    for (std::size_t index = 3; index < 7; ++index)
    {
        const wchar_t value = directoryName[index];
        if (!((value >= L'0' && value <= L'9') ||
              (value >= L'a' && value <= L'f') ||
              (value >= L'A' && value <= L'F')))
        {
            return;
        }
    }

    wchar_t tempPath[MAX_PATH]{};
    const DWORD tempPathLength = GetTempPathW(MAX_PATH, tempPath);
    if (tempPathLength == 0 || tempPathLength >= MAX_PATH)
        return;

    std::wstring tempRoot(tempPath, tempPathLength);
    while (tempRoot.size() > 3 &&
        (tempRoot.back() == L'\\' || tempRoot.back() == L'/'))
    {
        tempRoot.pop_back();
    }
    const std::wstring directoryParent = directory.parent_path().native();
    if (CompareStringOrdinal(tempRoot.c_str(), -1, directoryParent.c_str(), -1, TRUE)
        != CSTR_EQUAL)
    {
        return;
    }

    MoveFileExW(executable.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    MoveFileExW(directory.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
}

void ShowError(HWND owner, const std::wstring& message)
{
    MessageBoxW(owner, message.c_str(), L"Klyro Setup", MB_OK | MB_ICONERROR);
}

bool Utf8ToWide(const char* value, std::size_t length, std::wstring& result)
{
    if (length == 0 || length > static_cast<std::size_t>(INT_MAX))
    {
        return false;
    }
    const int required = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
        value, static_cast<int>(length), nullptr, 0);
    if (required <= 0)
    {
        return false;
    }
    result.resize(static_cast<std::size_t>(required));
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
        value, static_cast<int>(length), result.data(), required) == required;
}

std::uint32_t ReadU32(const BYTE*& cursor, const BYTE* end, bool& valid)
{
    if (!valid || static_cast<std::size_t>(end - cursor) < sizeof(std::uint32_t))
    {
        valid = false;
        return 0;
    }
    const std::uint32_t value = static_cast<std::uint32_t>(cursor[0])
        | (static_cast<std::uint32_t>(cursor[1]) << 8)
        | (static_cast<std::uint32_t>(cursor[2]) << 16)
        | (static_cast<std::uint32_t>(cursor[3]) << 24);
    cursor += sizeof(std::uint32_t);
    return value;
}

std::uint64_t ReadU64(const BYTE*& cursor, const BYTE* end, bool& valid)
{
    if (!valid || static_cast<std::size_t>(end - cursor) < sizeof(std::uint64_t))
    {
        valid = false;
        return 0;
    }
    std::uint64_t value = 0;
    for (unsigned int index = 0; index < 8; ++index)
    {
        value |= static_cast<std::uint64_t>(cursor[index]) << (index * 8);
    }
    cursor += sizeof(std::uint64_t);
    return value;
}

bool IsSafeRelativePath(const std::wstring& value, fs::path& path)
{
    if (value.empty() || value.front() == L'/' || value.front() == L'\\'
        || value.find(L':') != std::wstring::npos)
    {
        return false;
    }
    std::wstring normalized = value;
    std::replace(normalized.begin(), normalized.end(), L'/', L'\\');
    path = fs::path(normalized);
    if (path.is_absolute() || path.has_root_name() || path.has_root_directory())
    {
        return false;
    }
    for (const auto& component : path)
    {
        if (component.empty() || component == L"." || component == L"..")
        {
            return false;
        }
    }
    return true;
}

bool LoadPayload(std::vector<PayloadFile>& files, std::wstring& error)
{
    HMODULE module = GetModuleHandleW(nullptr);
    HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(IDR_KLYRO_PAYLOAD), RT_RCDATA);
    if (resource == nullptr)
    {
        error = ErrorMessage(L"Could not locate the embedded Klyro files");
        return false;
    }
    HGLOBAL loaded = LoadResource(module, resource);
    const BYTE* data = static_cast<const BYTE*>(LockResource(loaded));
    const DWORD resourceSize = SizeofResource(module, resource);
    if (data == nullptr || resourceSize < 12)
    {
        error = L"The embedded Klyro files are missing or incomplete.";
        return false;
    }

    const BYTE* cursor = data;
    const BYTE* end = data + resourceSize;
    if (memcmp(cursor, "KLYROPK1", 8) != 0)
    {
        error = L"The embedded Klyro files have an invalid format.";
        return false;
    }
    cursor += 8;
    bool valid = true;
    const std::uint32_t count = ReadU32(cursor, end, valid);
    if (!valid || count == 0 || count > 100000)
    {
        error = L"The embedded Klyro file list is invalid.";
        return false;
    }

    std::set<std::wstring> uniquePaths;
    files.clear();
    files.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        const std::uint32_t nameLength = ReadU32(cursor, end, valid);
        const std::uint64_t fileSize = ReadU64(cursor, end, valid);
        if (!valid || nameLength == 0 || nameLength > 32767
            || static_cast<std::size_t>(end - cursor) < nameLength)
        {
            error = L"The embedded Klyro file list is damaged.";
            return false;
        }
        std::wstring name;
        if (!Utf8ToWide(reinterpret_cast<const char*>(cursor), nameLength, name))
        {
            error = L"The embedded Klyro file list contains an invalid filename.";
            return false;
        }
        cursor += nameLength;

        fs::path relativePath;
        if (!IsSafeRelativePath(name, relativePath)
            || !uniquePaths.insert(relativePath.native()).second
            || fileSize > static_cast<std::uint64_t>(end - cursor)
            || fileSize > static_cast<std::uint64_t>(SIZE_MAX))
        {
            error = L"The embedded Klyro file list contains an unsafe or damaged path.";
            return false;
        }
        files.push_back({relativePath.native(), cursor, static_cast<std::size_t>(fileSize)});
        cursor += static_cast<std::size_t>(fileSize);
    }
    if (!valid || cursor != end)
    {
        error = L"The embedded Klyro files have an invalid length.";
        return false;
    }
    return true;
}

void SetStatus(const std::wstring& message, int progress)
{
    if (g_statusLabel != nullptr)
    {
        SetWindowTextW(g_statusLabel, message.c_str());
    }
    g_progress = progress;
    if (g_progressBar != nullptr)
    {
        InvalidateRect(g_progressBar, nullptr, FALSE);
    }
    if (g_window != nullptr)
    {
        UpdateWindow(g_statusLabel);
        UpdateWindow(g_progressBar);
    }
}

bool WriteShortcut(const fs::path& shortcutPath, const fs::path& target,
    const std::wstring& arguments, const fs::path& workingDirectory, std::wstring& error)
{
    std::error_code fileError;
    fs::create_directories(shortcutPath.parent_path(), fileError);
    if (fileError)
    {
        error = ErrorMessage(L"Could not create the Klyro shortcuts folder",
            static_cast<DWORD>(fileError.value()));
        return false;
    }

    IShellLinkW* shellLink = nullptr;
    HRESULT result = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
        IID_IShellLinkW, reinterpret_cast<void**>(&shellLink));
    if (FAILED(result))
    {
        error = L"Could not create a Klyro shortcut.";
        return false;
    }
    result = shellLink->SetPath(target.c_str());
    if (SUCCEEDED(result))
    {
        result = shellLink->SetArguments(arguments.c_str());
    }
    if (SUCCEEDED(result))
    {
        result = shellLink->SetWorkingDirectory(workingDirectory.c_str());
    }

    IPersistFile* persistFile = nullptr;
    if (SUCCEEDED(result))
    {
        result = shellLink->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&persistFile));
    }
    if (SUCCEEDED(result))
    {
        result = persistFile->Save(shortcutPath.c_str(), TRUE);
        persistFile->Release();
    }
    shellLink->Release();
    if (FAILED(result))
    {
        error = L"Could not save a Klyro shortcut.";
        return false;
    }
    return true;
}

bool WriteRegistryString(HKEY key, const wchar_t* name, const std::wstring& value)
{
    return RegSetValueExW(key, name, 0, REG_SZ,
        reinterpret_cast<const BYTE*>(value.c_str()),
        static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

bool RegisterInstallation(const fs::path& installPath, std::wstring& error)
{
    HKEY installKey = nullptr;
    LONG result = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Klyro", 0, nullptr, 0,
        KEY_SET_VALUE, nullptr, &installKey, nullptr);
    if (result != ERROR_SUCCESS)
    {
        error = ErrorMessage(L"Could not save the Klyro installation location", result);
        return false;
    }
    const bool installPathSaved = WriteRegistryString(installKey, L"InstallDir", installPath.native());
    RegCloseKey(installKey);
    if (!installPathSaved)
    {
        error = L"Could not save the Klyro installation location in the registry.";
        return false;
    }

    HKEY uninstallKey = nullptr;
    result = RegCreateKeyExW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Klyro", 0, nullptr, 0,
        KEY_SET_VALUE, nullptr, &uninstallKey, nullptr);
    if (result != ERROR_SUCCESS)
    {
        error = ErrorMessage(L"Could not register Klyro in Windows Apps & features", result);
        return false;
    }

    const std::wstring uninstallCommand = L"\"" + (installPath / L"Uninstall.exe").native()
        + L"\" /uninstall";
    const bool saved =
        WriteRegistryString(uninstallKey, L"DisplayName", L"Klyro") &&
        WriteRegistryString(uninstallKey, L"DisplayVersion", KLYRO_VERSION_STRING) &&
        WriteRegistryString(uninstallKey, L"Publisher", L"Klyro") &&
        WriteRegistryString(uninstallKey, L"InstallLocation", installPath.native()) &&
        WriteRegistryString(uninstallKey, L"DisplayIcon", (installPath / L"klyro-client.exe").native()) &&
        WriteRegistryString(uninstallKey, L"UninstallString", uninstallCommand);
    const DWORD noModify = 1;
    const DWORD noRepair = 1;
    const bool flagsSaved =
        RegSetValueExW(uninstallKey, L"NoModify", 0, REG_DWORD,
            reinterpret_cast<const BYTE*>(&noModify), sizeof(noModify)) == ERROR_SUCCESS &&
        RegSetValueExW(uninstallKey, L"NoRepair", 0, REG_DWORD,
            reinterpret_cast<const BYTE*>(&noRepair), sizeof(noRepair)) == ERROR_SUCCESS;
    RegCloseKey(uninstallKey);
    if (!saved || !flagsSaved)
    {
        error = L"Could not finish registering Klyro in Windows Apps & features.";
        return false;
    }
    return true;
}

bool InstallKlyro(const fs::path& installPath, bool createDesktopShortcut,
    std::vector<PayloadFile>& files, std::wstring& error)
{
    if (installPath.empty() || !installPath.has_root_path())
    {
        error = L"Choose a valid installation folder.";
        return false;
    }
    if (installPath == installPath.root_path())
    {
        error = L"Choose a folder below the drive root.";
        return false;
    }
    std::error_code fileError;
    fs::create_directories(installPath, fileError);
    if (fileError)
    {
        error = ErrorMessage(L"Could not create the installation folder",
            static_cast<DWORD>(fileError.value()));
        return false;
    }

    for (std::size_t index = 0; index < files.size(); ++index)
    {
        const auto destination = installPath / files[index].relativePath;
        fs::create_directories(destination.parent_path(), fileError);
        if (fileError)
        {
            error = ErrorMessage(L"Could not create an installation folder",
                static_cast<DWORD>(fileError.value()));
            return false;
        }
        SetStatus(L"Installing Klyro files...", static_cast<int>(
            (index * 85) / files.size()));
        HANDLE output = CreateFileW(destination.c_str(), GENERIC_WRITE, 0, nullptr,
            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (output == INVALID_HANDLE_VALUE)
        {
            error = ErrorMessage(L"Could not install " + files[index].relativePath);
            return false;
        }

        std::size_t remaining = files[index].size;
        const BYTE* cursor = files[index].data;
        bool writeSucceeded = true;
        while (remaining > 0)
        {
            const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(remaining, 1u << 20));
            DWORD written = 0;
            if (!WriteFile(output, cursor, chunk, &written, nullptr) || written != chunk)
            {
                writeSucceeded = false;
                break;
            }
            cursor += written;
            remaining -= written;
        }
        const DWORD writeError = GetLastError();
        CloseHandle(output);
        if (!writeSucceeded)
        {
            error = ErrorMessage(L"Could not write " + files[index].relativePath, writeError);
            return false;
        }
    }

    wchar_t executablePath[MAX_PATH];
    const DWORD executableLength = GetModuleFileNameW(nullptr, executablePath, MAX_PATH);
    if (executableLength == 0 || executableLength >= MAX_PATH)
    {
        error = ErrorMessage(L"Could not locate the Klyro setup executable");
        return false;
    }
    const fs::path uninstaller = installPath / L"Uninstall.exe";
    if (!CopyFileW(executablePath, uninstaller.c_str(), FALSE))
    {
        error = ErrorMessage(L"Could not create the Klyro uninstaller");
        return false;
    }

    PWSTR programsDirectory = nullptr;
    HRESULT result = SHGetKnownFolderPath(FOLDERID_Programs, KF_FLAG_CREATE, nullptr, &programsDirectory);
    if (FAILED(result))
    {
        error = L"Could not locate the Windows Start Menu folder.";
        return false;
    }
    const fs::path startMenu = fs::path(programsDirectory) / L"Klyro";
    CoTaskMemFree(programsDirectory);
    if (!WriteShortcut(startMenu / L"Klyro.lnk", installPath / L"klyro-client.exe",
            L"", installPath, error)
        || !WriteShortcut(startMenu / L"Uninstall Klyro.lnk", uninstaller,
            L"/uninstall", installPath, error))
    {
        return false;
    }
    if (fs::exists(installPath / L"KlyroDebugger.exe")
        && !WriteShortcut(startMenu / L"Klyro Debugger.lnk",
            installPath / L"KlyroDebugger.exe", L"", installPath, error))
    {
        return false;
    }

    if (createDesktopShortcut)
    {
        PWSTR desktopDirectory = nullptr;
        result = SHGetKnownFolderPath(FOLDERID_Desktop, KF_FLAG_CREATE, nullptr, &desktopDirectory);
        if (FAILED(result))
        {
            error = L"Could not locate the Windows Desktop folder.";
            return false;
        }
        const fs::path desktopShortcut = fs::path(desktopDirectory) / L"Klyro.lnk";
        CoTaskMemFree(desktopDirectory);
        if (!WriteShortcut(desktopShortcut, installPath / L"klyro-client.exe",
                L"", installPath, error))
        {
            return false;
        }
    }

    if (!RegisterInstallation(installPath, error))
    {
        return false;
    }
    SetStatus(L"Klyro is ready.", 100);
    return true;
}

bool UninstallKlyro(std::vector<PayloadFile>& files, std::wstring& error)
{
    wchar_t executablePath[MAX_PATH];
    const DWORD executableLength = GetModuleFileNameW(nullptr, executablePath, MAX_PATH);
    if (executableLength == 0 || executableLength >= MAX_PATH)
    {
        error = ErrorMessage(L"Could not locate the installed Klyro files");
        return false;
    }
    const fs::path uninstallerPath(executablePath);
    const fs::path installPath = uninstallerPath.parent_path();
    if (installPath.empty() || installPath == installPath.root_path())
    {
        error = L"The Klyro installation folder is not valid.";
        return false;
    }
    if (MessageBoxW(nullptr,
            L"Remove Klyro and its installed program files from this computer?\n\n"
            L"Your account data and saved session will be kept.",
            L"Uninstall Klyro", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
    {
        return true;
    }

    std::set<fs::path> directories;
    for (const auto& file : files)
    {
        const fs::path destination = installPath / file.relativePath;
        if (!DeleteFileW(destination.c_str()))
        {
            const DWORD errorCode = GetLastError();
            if (errorCode != ERROR_FILE_NOT_FOUND && errorCode != ERROR_PATH_NOT_FOUND)
            {
                error = ErrorMessage(L"Could not remove " + file.relativePath, errorCode);
                return false;
            }
        }
        for (fs::path parent = destination.parent_path(); parent != installPath
            && parent.native().size() > installPath.native().size();
            parent = parent.parent_path())
        {
            directories.insert(parent);
        }
    }

    std::vector<fs::path> orderedDirectories(directories.begin(), directories.end());
    std::sort(orderedDirectories.begin(), orderedDirectories.end(),
        [](const fs::path& left, const fs::path& right)
        {
            return left.native().size() > right.native().size();
        });
    for (const auto& directory : orderedDirectories)
    {
        RemoveDirectoryW(directory.c_str());
    }
    RemoveDirectoryW(installPath.c_str());

    PWSTR programsDirectory = nullptr;
    HRESULT folderResult = SHGetKnownFolderPath(
        FOLDERID_Programs, KF_FLAG_DEFAULT, nullptr, &programsDirectory);
    if (FAILED(folderResult))
    {
        error = L"Could not locate the Windows Start Menu folder.";
        return false;
    }
    {
        const fs::path startMenu = fs::path(programsDirectory) / L"Klyro";
        for (const auto& shortcut : {startMenu / L"Klyro.lnk",
                startMenu / L"Klyro Debugger.lnk",
                startMenu / L"Uninstall Klyro.lnk"})
        {
            if (!DeleteFileW(shortcut.c_str()))
            {
                const DWORD errorCode = GetLastError();
                if (errorCode != ERROR_FILE_NOT_FOUND && errorCode != ERROR_PATH_NOT_FOUND)
                {
                    error = ErrorMessage(L"Could not remove a Klyro Start Menu shortcut", errorCode);
                    CoTaskMemFree(programsDirectory);
                    return false;
                }
            }
        }
        RemoveDirectoryW(startMenu.c_str());
        CoTaskMemFree(programsDirectory);
    }
    PWSTR desktopDirectory = nullptr;
    folderResult = SHGetKnownFolderPath(
        FOLDERID_Desktop, KF_FLAG_DEFAULT, nullptr, &desktopDirectory);
    if (FAILED(folderResult))
    {
        error = L"Could not locate the Windows Desktop folder.";
        return false;
    }
    {
        if (!DeleteFileW((fs::path(desktopDirectory) / L"Klyro.lnk").c_str()))
        {
            const DWORD errorCode = GetLastError();
            if (errorCode != ERROR_FILE_NOT_FOUND && errorCode != ERROR_PATH_NOT_FOUND)
            {
                error = ErrorMessage(L"Could not remove the Klyro desktop shortcut", errorCode);
                CoTaskMemFree(desktopDirectory);
                return false;
            }
        }
        CoTaskMemFree(desktopDirectory);
    }
    if (!MoveFileExW(uninstallerPath.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT))
    {
        error = ErrorMessage(L"Could not schedule removal of the Klyro uninstaller");
        return false;
    }
    LONG registryResult = RegDeleteKeyW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Klyro");
    if (registryResult != ERROR_SUCCESS && registryResult != ERROR_FILE_NOT_FOUND)
    {
        error = ErrorMessage(L"Could not remove the Klyro Apps & features entry",
            static_cast<DWORD>(registryResult));
        return false;
    }
    registryResult = RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\Klyro");
    if (registryResult != ERROR_SUCCESS && registryResult != ERROR_FILE_NOT_FOUND)
    {
        error = ErrorMessage(L"Could not remove the Klyro settings registry key",
            static_cast<DWORD>(registryResult));
        return false;
    }
    MessageBoxW(nullptr,
        L"Klyro has been removed. Windows will delete the uninstaller after a restart.",
        L"Uninstall Klyro", MB_OK | MB_ICONINFORMATION);
    return true;
}

int RunUpdate(DWORD gameProcessId, const fs::path& installPath)
{
    if (gameProcessId == 0)
    {
        ShowError(nullptr, L"The update command did not include a valid game process.");
        return 1;
    }

    HANDLE gameProcess = OpenProcess(SYNCHRONIZE, FALSE, gameProcessId);
    if (gameProcess == nullptr && GetLastError() != ERROR_INVALID_PARAMETER)
    {
        ShowError(nullptr, ErrorMessage(L"Could not wait for Klyro to close"));
        return 1;
    }
    if (gameProcess != nullptr)
    {
        const DWORD waitResult = WaitForSingleObject(gameProcess, INFINITE);
        CloseHandle(gameProcess);
        if (waitResult != WAIT_OBJECT_0)
        {
            ShowError(nullptr, ErrorMessage(L"Could not wait for Klyro to close"));
            return 1;
        }
    }

    g_updateMode = true;
    g_updateInstallPath = installPath;
    return RunInstaller(GetModuleHandleW(nullptr), SW_SHOWNORMAL);
}

void SetControlFont(HWND control, HFONT font)
{
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
}

HWND CreateText(HWND parent, const wchar_t* text, int x, int y, int width, int height,
    int id, HFONT font)
{
    HWND control = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE,
        x, y, width, height, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr), nullptr);
    SetControlFont(control, font);
    return control;
}

void FillRoundedRect(HDC deviceContext, const RECT& rectangle, int radius,
    COLORREF fill, COLORREF border)
{
    HBRUSH brush = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ oldBrush = SelectObject(deviceContext, brush);
    HGDIOBJ oldPen = SelectObject(deviceContext, pen);
    RoundRect(deviceContext, rectangle.left, rectangle.top, rectangle.right,
        rectangle.bottom, radius * 2, radius * 2);
    SelectObject(deviceContext, oldPen);
    SelectObject(deviceContext, oldBrush);
    DeleteObject(pen);
    DeleteObject(brush);
}

void ApplyDarkTitleBar(HWND window)
{
    const BOOL dark = TRUE;
    constexpr DWORD kDarkModeAttribute = 20;
    constexpr DWORD kLegacyDarkModeAttribute = 19;
    if (FAILED(DwmSetWindowAttribute(window, kDarkModeAttribute, &dark, sizeof(dark))))
    {
        DwmSetWindowAttribute(window, kLegacyDarkModeAttribute, &dark, sizeof(dark));
    }
}

void DrawProgressTrack(HDC deviceContext, const RECT& track, int value)
{
    const int trackHeight = static_cast<int>(track.bottom - track.top);
    FillRect(deviceContext, &track, g_panelBrush);
    FillRoundedRect(deviceContext, track, std::max(1, trackHeight / 2), kFieldColor,
        kBorderColor);
    const RECT inner{track.left + 1, track.top + 1, track.right - 1, track.bottom - 1};
    const int innerWidth = static_cast<int>(inner.right - inner.left);
    const int innerHeight = static_cast<int>(inner.bottom - inner.top);
    if (innerWidth <= 0)
        return;
    const int filled = innerWidth * std::clamp(value, 0, 100) / 100;
    if (filled <= 0)
        return;
    const int saved = SaveDC(deviceContext);
    IntersectClipRect(deviceContext, inner.left, inner.top, inner.left + filled, inner.bottom);
    FillRoundedRect(deviceContext, inner, std::max(1, innerHeight / 2), kAccentColor,
        kAccentColor);
    RestoreDC(deviceContext, saved);
}

void DrawOwnerButton(const DRAWITEMSTRUCT& item, HFONT font, bool primary)
{
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    COLORREF fill = kSurfaceRaisedColor;
    COLORREF border = kBorderColor;
    COLORREF glyph = kSoftTextColor;
    if (primary)
    {
        fill = pressed ? kAccentHoverColor : kAccentColor;
        border = kAccentColor;
        glyph = RGB(255, 255, 255);
    }
    else if (pressed)
    {
        fill = kSurfaceHoverColor;
        glyph = kTextColor;
    }
    if (disabled)
    {
        fill = kSurfaceRaisedColor;
        border = kBorderSoftColor;
        glyph = kFaintColor;
    }
    FillRect(item.hDC, &item.rcItem, g_panelBrush);
    FillRoundedRect(item.hDC, item.rcItem, 9, fill, border);
    wchar_t text[128]{};
    GetWindowTextW(item.hwndItem, text, 128);
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, glyph);
    SelectObject(item.hDC, font);
    RECT textRect = item.rcItem;
    DrawTextW(item.hDC, text, -1, &textRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (!disabled && (item.itemState & ODS_FOCUS) != 0)
    {
        RECT focus = item.rcItem;
        InflateRect(&focus, -4, -4);
        DrawFocusRect(item.hDC, &focus);
    }
}

void DrawCheckbox(const DRAWITEMSTRUCT& item, HFONT font, const wchar_t* text,
    bool checked, bool disabled)
{
    FillRect(item.hDC, &item.rcItem, g_panelBrush);
    const int height = static_cast<int>(item.rcItem.bottom - item.rcItem.top);
    const RECT box{item.rcItem.left, item.rcItem.top + (height - 18) / 2,
        item.rcItem.left + 18, item.rcItem.top + (height - 18) / 2 + 18};
    if (checked)
    {
        FillRoundedRect(item.hDC, box, 5, disabled ? kFieldColor : kAccentColor,
            disabled ? kBorderColor : kAccentColor);
        if (!disabled)
        {
            const POINT points[] = {
                {box.left + 4, box.top + 9},
                {box.left + 7, box.top + 12},
                {box.left + 13, box.top + 5}};
            HPEN pen = CreatePen(PS_SOLID, 2, RGB(255, 255, 255));
            HGDIOBJ oldPen = SelectObject(item.hDC, pen);
            Polyline(item.hDC, points, 3);
            SelectObject(item.hDC, oldPen);
            DeleteObject(pen);
        }
    }
    else
    {
        FillRoundedRect(item.hDC, box, 5, kFieldColor, kBorderColor);
    }
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, disabled ? kMutedColor
        : checked ? kTextColor : kSoftTextColor);
    SelectObject(item.hDC, font);
    RECT label = item.rcItem;
    label.left += 28;
    DrawTextW(item.hDC, text, -1, &label, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (!disabled && (item.itemState & ODS_FOCUS) != 0)
    {
        RECT focus = item.rcItem;
        focus.left += 26;
        InflateRect(&focus, -2, -4);
        DrawFocusRect(item.hDC, &focus);
    }
}

LRESULT CALLBACK WindowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
    {
        const std::wstring versionText = L"Version " + std::wstring(KLYRO_VERSION_STRING);
        if (g_updateMode)
        {
            CreateText(window, L"Klyro", 84, 30, 130, 32, 0, g_titleFont);
            CreateText(window, L"Desktop client", 84, 60, 140, 18, 0, g_smallFont);
            CreateText(window, L"Keeping your client current.", 28, 102, 184, 46,
                0, g_smallFont);
            CreateText(window, versionText.c_str(), 28, 260, 184, 18, 0, g_smallFont);
            CreateText(window, L"Installing Klyro update", 284, 46, 232, 30,
                0, g_titleFont);
            g_subtitleLabel = CreateText(window, L"Updating the game files...", 284, 82,
                232, 20, 0, g_bodyFont);
            g_statusLabel = CreateText(window, L"Preparing the update...", 284, 126,
                232, 18, kStatusLabel, g_smallFont);
            g_progressBar = CreateWindowExW(0, L"STATIC", nullptr,
                WS_CHILD | WS_VISIBLE | SS_OWNERDRAW, 284, 152, 232, 10, window,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(kProgressBar)),
                GetModuleHandleW(nullptr), nullptr);
            g_busy = true;
            HWND launch = CreateWindowW(L"BUTTON", L"Start Klyro",
                WS_CHILD | BS_OWNERDRAW | BS_DEFPUSHBUTTON | WS_TABSTOP, 388, 216, 128, 36,
                window, reinterpret_cast<HMENU>(kUpdateLaunchButton),
                GetModuleHandleW(nullptr), nullptr);
            SetControlFont(launch, g_bodyFont);
            EnableWindow(launch, FALSE);
            ShowWindow(launch, SW_HIDE);
            return 0;
        }

        CreateText(window, L"Klyro", 84, 30, 130, 32, 0, g_titleFont);
        CreateText(window, L"Desktop client", 84, 60, 140, 18, 0, g_smallFont);
        CreateText(window, L"Your games, friends, and account.", 28, 102, 184, 46,
            0, g_smallFont);
        CreateText(window, versionText.c_str(), 28, 380, 184, 18, 0, g_smallFont);
        CreateText(window, L"Welcome to Klyro", 292, 48, 320, 32, 0, g_titleFont);
        g_subtitleLabel = CreateText(window, L"Install the Klyro desktop client", 292, 84,
            320, 20, 0, g_bodyFont);
        g_pathLabel = CreateText(window, L"Install location", 292, 126, 320, 18,
            0, g_smallFont);
        g_pathInput = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 293, 151, 234, 32, window,
            reinterpret_cast<HMENU>(kInstallPath), GetModuleHandleW(nullptr), nullptr);
        SetControlFont(g_pathInput, g_bodyFont);
        SetWindowRgn(g_pathInput, CreateRoundRectRgn(0, 0, 235, 33, 14, 14), TRUE);
        SendMessageW(g_pathInput, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
            MAKELONG(8, 8));
        HWND browse = CreateWindowW(L"BUTTON", L"Browse",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
            536, 150, 76, 34, window, reinterpret_cast<HMENU>(kBrowseButton),
            GetModuleHandleW(nullptr), nullptr);
        SetControlFont(browse, g_bodyFont);
        HWND desktopShortcut = CreateWindowW(L"BUTTON", L"Create a desktop shortcut",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | BS_AUTOCHECKBOX | WS_TABSTOP, 292, 204,
            320, 24, window, reinterpret_cast<HMENU>(kDesktopShortcut),
            GetModuleHandleW(nullptr), nullptr);
        SetControlFont(desktopShortcut, g_bodyFont);
        HWND launchClient = CreateWindowW(L"BUTTON", L"Launch Klyro when setup finishes",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | BS_AUTOCHECKBOX | WS_TABSTOP, 292, 234,
            320, 24, window, reinterpret_cast<HMENU>(kLaunchClient),
            GetModuleHandleW(nullptr), nullptr);
        SetControlFont(launchClient, g_bodyFont);
        g_statusLabel = CreateText(window, L"Ready to install.", 292, 280, 320, 18,
            kStatusLabel, g_smallFont);
        g_progressBar = CreateWindowExW(0, L"STATIC", nullptr,
            WS_CHILD | WS_VISIBLE | SS_OWNERDRAW, 292, 308, 320, 10, window,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kProgressBar)),
            GetModuleHandleW(nullptr), nullptr);
        HWND install = CreateWindowW(L"BUTTON", L"Install Klyro", WS_CHILD | WS_VISIBLE
                | BS_OWNERDRAW | BS_DEFPUSHBUTTON | WS_TABSTOP, 470, 340, 142, 38, window,
            reinterpret_cast<HMENU>(kInstallButton), GetModuleHandleW(nullptr), nullptr);
        SetControlFont(install, g_bodyFont);

        wchar_t existingPath[32768];
        DWORD existingPathSize = static_cast<DWORD>(sizeof(existingPath));
        HKEY key = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Klyro", 0, KEY_QUERY_VALUE, &key)
            == ERROR_SUCCESS)
        {
            if (RegQueryValueExW(key, L"InstallDir", nullptr, nullptr,
                    reinterpret_cast<BYTE*>(existingPath), &existingPathSize) == ERROR_SUCCESS)
            {
                SetWindowTextW(g_pathInput, existingPath);
            }
            RegCloseKey(key);
        }
        if (GetWindowTextLengthW(g_pathInput) == 0)
        {
            wchar_t localAppData[MAX_PATH];
            const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
            if (length > 0 && length < MAX_PATH)
            {
                SetWindowTextW(g_pathInput, (fs::path(localAppData) / L"Klyro").c_str());
            }
        }
        return 0;
    }

    case kInstallUpdateMessage:
    {
        std::vector<PayloadFile> files;
        std::wstring error;
        if (!LoadPayload(files, error)
            || !InstallKlyro(g_updateInstallPath, false, files, error))
        {
            SetStatus(L"The update could not be completed.", 0);
            ShowError(window, error);
            g_busy = false;
            HWND launch = GetDlgItem(window, kUpdateLaunchButton);
            ShowWindow(launch, SW_SHOW);
            EnableWindow(launch, TRUE);
            SetFocus(launch);
            return 0;
        }

        SetStatus(L"Launching the updated game...", 100);
        const fs::path client = g_updateInstallPath / L"klyro-client.exe";
        const HINSTANCE launchResult = ShellExecuteW(window, L"open", client.c_str(),
            nullptr, g_updateInstallPath.c_str(), SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(launchResult) <= 32)
        {
            SetStatus(L"The update installed, but the game did not start.", 100);
            ShowError(window, L"Klyro was updated, but Windows could not restart the game.");
            g_busy = false;
            HWND launch = GetDlgItem(window, kUpdateLaunchButton);
            ShowWindow(launch, SW_SHOW);
            EnableWindow(launch, TRUE);
            SetFocus(launch);
            return 0;
        }

        DestroyWindow(window);
        return 0;
    }

    case WM_COMMAND:
    {
        if (HIWORD(wParam) == EN_SETFOCUS || HIWORD(wParam) == EN_KILLFOCUS)
        {
            if (LOWORD(wParam) == kInstallPath)
            {
                const bool focused = HIWORD(wParam) == EN_SETFOCUS;
                if (g_pathFocused != focused)
                {
                    g_pathFocused = focused;
                    InvalidateRect(window, nullptr, FALSE);
                }
            }
            return 0;
        }
        if (LOWORD(wParam) == IDCANCEL)
        {
            PostMessageW(window, WM_CLOSE, 0, 0);
            return 0;
        }
        if (LOWORD(wParam) == IDOK)
        {
            HWND target = g_updateMode ? GetDlgItem(window, kUpdateLaunchButton)
                : GetDlgItem(window, kInstallButton);
            if (target != nullptr && IsWindowVisible(target) && IsWindowEnabled(target))
            {
                PostMessageW(window, WM_COMMAND,
                    MAKEWPARAM(GetDlgCtrlID(target), BN_CLICKED),
                    reinterpret_cast<LPARAM>(target));
            }
            return 0;
        }
        const bool clicked = HIWORD(wParam) == BN_CLICKED;
        if (clicked && (LOWORD(wParam) == kDesktopShortcut || LOWORD(wParam) == kLaunchClient))
        {
            bool& checked = LOWORD(wParam) == kDesktopShortcut
                ? g_desktopShortcut : g_launchClient;
            checked = !checked;
            InvalidateRect(reinterpret_cast<HWND>(lParam), nullptr, TRUE);
            return 0;
        }
        if (clicked && g_updateMode && LOWORD(wParam) == kUpdateLaunchButton)
        {
            const fs::path client = g_updateInstallPath / L"klyro-client.exe";
            const HINSTANCE launchResult = ShellExecuteW(window, L"open", client.c_str(),
                nullptr, g_updateInstallPath.c_str(), SW_SHOWNORMAL);
            if (reinterpret_cast<INT_PTR>(launchResult) <= 32)
            {
                ShowError(window, L"Windows could not start Klyro.");
                return 0;
            }
            DestroyWindow(window);
            return 0;
        }
        if (clicked && LOWORD(wParam) == kBrowseButton)
        {
            BROWSEINFOW browseInfo{};
            browseInfo.hwndOwner = window;
            browseInfo.lpszTitle = L"Choose the Klyro install folder";
            browseInfo.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
            PIDLIST_ABSOLUTE folder = SHBrowseForFolderW(&browseInfo);
            if (folder != nullptr)
            {
                wchar_t selectedPath[MAX_PATH];
                if (SHGetPathFromIDListW(folder, selectedPath))
                {
                    SetWindowTextW(g_pathInput, selectedPath);
                }
                CoTaskMemFree(folder);
            }
            return 0;
        }
        if (clicked && LOWORD(wParam) == kInstallButton)
        {
            g_busy = true;
            HWND installButton = GetDlgItem(window, kInstallButton);
            EnableWindow(installButton, FALSE);
            EnableWindow(g_pathInput, FALSE);
            EnableWindow(GetDlgItem(window, kBrowseButton), FALSE);
            EnableMenuItem(GetSystemMenu(window, FALSE), SC_CLOSE, MF_BYCOMMAND | MF_GRAYED);
            const int length = GetWindowTextLengthW(g_pathInput);
            std::wstring pathText(static_cast<std::size_t>(length) + 1, L'\0');
            GetWindowTextW(g_pathInput, pathText.data(), length + 1);
            pathText.resize(static_cast<std::size_t>(length));
            if (pathText.empty())
            {
                ShowError(window, L"Choose an installation folder to continue.");
                g_busy = false;
                EnableWindow(installButton, TRUE);
                EnableWindow(g_pathInput, TRUE);
                EnableWindow(GetDlgItem(window, kBrowseButton), TRUE);
                EnableMenuItem(GetSystemMenu(window, FALSE), SC_CLOSE, MF_BYCOMMAND | MF_ENABLED);
                return 0;
            }
            std::vector<PayloadFile> files;
            std::wstring error;
            if (!LoadPayload(files, error)
                || !InstallKlyro(fs::path(pathText),
                    g_desktopShortcut,
                    files, error))
            {
                SetStatus(L"Setup could not complete.", 0);
                ShowError(window, error);
                g_busy = false;
                EnableWindow(installButton, TRUE);
                EnableWindow(g_pathInput, TRUE);
                EnableWindow(GetDlgItem(window, kBrowseButton), TRUE);
                EnableMenuItem(GetSystemMenu(window, FALSE), SC_CLOSE, MF_BYCOMMAND | MF_ENABLED);
                return 0;
            }
            if (g_launchClient)
            {
                const fs::path client = fs::path(pathText) / L"klyro-client.exe";
                const HINSTANCE result = ShellExecuteW(window, L"open", client.c_str(),
                    nullptr, fs::path(pathText).c_str(), SW_SHOWNORMAL);
                if (reinterpret_cast<INT_PTR>(result) <= 32)
                {
                    ShowError(window, L"Klyro installed successfully, but Windows could not launch it.");
                }
            }
            DestroyWindow(window);
            return 0;
        }
        return 0;
    }

    case WM_DRAWITEM:
    {
        LPDRAWITEMSTRUCT item = reinterpret_cast<LPDRAWITEMSTRUCT>(lParam);
        if (item == nullptr)
        {
            return TRUE;
        }
        if (item->CtlID == kProgressBar)
        {
            DrawProgressTrack(item->hDC, item->rcItem, g_progress);
            return TRUE;
        }

        const bool disabled = (item->itemState & ODS_DISABLED) != 0;
        const bool checkbox = item->CtlID == kDesktopShortcut || item->CtlID == kLaunchClient;
        if (checkbox)
        {
            wchar_t text[128]{};
            GetWindowTextW(item->hwndItem, text, 128);
            const bool checked = item->CtlID == kDesktopShortcut
                ? g_desktopShortcut : g_launchClient;
            DrawCheckbox(*item, g_bodyFont, text, checked, disabled);
            return TRUE;
        }

        const bool primary = item->CtlID == kInstallButton
            || item->CtlID == kUpdateLaunchButton;
        DrawOwnerButton(*item, g_bodyFont, primary);
        return TRUE;
    }

    case WM_CTLCOLOREDIT:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        SetTextColor(deviceContext, kTextColor);
        SetBkColor(deviceContext, kFieldColor);
        return reinterpret_cast<LRESULT>(g_fieldBrush);
    }

    case WM_CTLCOLORBTN:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        SetTextColor(deviceContext, kTextColor);
        SetBkColor(deviceContext, kPanelColor);
        return reinterpret_cast<LRESULT>(g_panelBrush);
    }

    case WM_CTLCOLORSTATIC:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        const HWND control = reinterpret_cast<HWND>(lParam);
        RECT rectangle{};
        GetWindowRect(control, &rectangle);
        MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&rectangle), 2);
        if (rectangle.left < kSidebarWidth)
        {
            SetTextColor(deviceContext, rectangle.top < 50 ? kTextColor : kMutedColor);
            SetBkColor(deviceContext, kSidebarColor);
            return reinterpret_cast<LRESULT>(g_sidebarBrush);
        }
        if (control == g_statusLabel)
            SetTextColor(deviceContext, kMutedColor);
        else if (control == g_subtitleLabel || control == g_pathLabel)
            SetTextColor(deviceContext, kSoftTextColor);
        else
            SetTextColor(deviceContext, kTextColor);
        SetBkColor(deviceContext, kPanelColor);
        return reinterpret_cast<LRESULT>(g_panelBrush);
    }

    case WM_ERASEBKGND:
    {
        RECT client{};
        GetClientRect(window, &client);
        FillRect(reinterpret_cast<HDC>(wParam), &client, g_windowBrush);
        RECT panel = client;
        panel.right = kSidebarWidth;
        FillRect(reinterpret_cast<HDC>(wParam), &panel, g_sidebarBrush);
        return 1;
    }

    case WM_PAINT:
    {
        PAINTSTRUCT paint{};
        HDC deviceContext = BeginPaint(window, &paint);
        RECT client{};
        GetClientRect(window, &client);
        FillRect(deviceContext, &client, g_windowBrush);
        RECT panel = client;
        panel.right = kSidebarWidth;
        FillRect(deviceContext, &panel, g_sidebarBrush);
        RECT divider{kSidebarWidth, 0, kSidebarWidth + 1, client.bottom};
        FillRect(deviceContext, &divider, g_borderBrush);
        RECT tile{28, 28, 70, 70};
        FillRoundedRect(deviceContext, tile, 10, kAccentColor, kAccentColor);
        SetBkMode(deviceContext, TRANSPARENT);
        SetTextColor(deviceContext, RGB(255, 255, 255));
        SelectObject(deviceContext, g_titleFont);
        DrawTextW(deviceContext, L"K", -1, &tile,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        const RECT card = g_updateMode ? RECT{264, 24, 536, 276}
                                       : RECT{268, 24, 636, 396};
        FillRoundedRect(deviceContext, card, 14, kPanelColor, kBorderColor);
        if (!g_updateMode)
        {
            const RECT fieldBox{292, 150, 528, 184};
            if (g_pathFocused)
            {
                const RECT ring{fieldBox.left - 3, fieldBox.top - 3, fieldBox.right + 3,
                    fieldBox.bottom + 3};
                FillRoundedRect(deviceContext, ring, 12, kPanelColor, kAccentColor);
            }
            FillRoundedRect(deviceContext, fieldBox, 9, kFieldColor,
                g_pathFocused ? kAccentColor : kBorderColor);
        }
        EndPaint(window, &paint);
        return 0;
    }

    case WM_CLOSE:
        if (g_busy)
            return 0;
        DestroyWindow(window);
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

int RunInstaller(HINSTANCE instance, int showCommand)
{
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&controls);
    g_titleFont = CreateFontW(22, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_bodyFont = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_smallFont = CreateFontW(13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_windowBrush = CreateSolidBrush(kWindowColor);
    g_panelBrush = CreateSolidBrush(kPanelColor);
    g_sidebarBrush = CreateSolidBrush(kSidebarColor);
    g_fieldBrush = CreateSolidBrush(kFieldColor);
    g_borderBrush = CreateSolidBrush(kBorderSoftColor);

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = WindowProcedure;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hbrBackground = g_windowBrush;
    windowClass.lpszClassName = L"KlyroSetupWindow";
    if (!RegisterClassExW(&windowClass))
    {
        ShowError(nullptr, ErrorMessage(L"Could not start Klyro Setup"));
        return 1;
    }

    RECT bounds{0, 0, g_updateMode ? 560 : 660, g_updateMode ? 300 : 420};
    AdjustWindowRect(&bounds, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    g_window = CreateWindowExW(WS_EX_CONTROLPARENT, windowClass.lpszClassName,
        g_updateMode ? L"Klyro Update" : L"Klyro Setup",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, bounds.right - bounds.left, bounds.bottom - bounds.top,
        nullptr, nullptr, instance, nullptr);
    if (g_window == nullptr)
    {
        ShowError(nullptr, ErrorMessage(L"Could not open Klyro Setup"));
        return 1;
    }
    ApplyDarkTitleBar(g_window);
    ShowWindow(g_window, showCommand);
    UpdateWindow(g_window);
    if (g_updateMode)
    {
        PostMessageW(g_window, kInstallUpdateMessage, 0, 0);
    }

    if (!g_updateMode && g_pathInput != nullptr)
    {
        SetFocus(g_pathInput);
    }
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        if (IsDialogMessageW(g_window, &message))
        {
            continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    DeleteObject(g_titleFont);
    DeleteObject(g_bodyFont);
    DeleteObject(g_smallFont);
    DeleteObject(g_windowBrush);
    DeleteObject(g_panelBrush);
    DeleteObject(g_sidebarBrush);
    DeleteObject(g_fieldBrush);
    DeleteObject(g_borderBrush);
    return static_cast<int>(message.wParam);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand)
{
    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(comResult) && comResult != RPC_E_CHANGED_MODE)
    {
        ShowError(nullptr, L"Could not initialize Windows installer services.");
        return 1;
    }

    int argumentCount = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
    const bool uninstall = arguments != nullptr && argumentCount > 1
        && _wcsicmp(arguments[1], L"/uninstall") == 0;
    const bool update = arguments != nullptr && argumentCount > 1
        && _wcsicmp(arguments[1], L"/update") == 0;
    DWORD gameProcessId = 0;
    fs::path updatePath;
    if (update && argumentCount == 4)
    {
        wchar_t* end = nullptr;
        const unsigned long parsedProcessId = std::wcstoul(arguments[2], &end, 10);
        if (end != arguments[2] && *end == L'\0' && parsedProcessId <= MAXDWORD)
        {
            gameProcessId = static_cast<DWORD>(parsedProcessId);
            updatePath = arguments[3];
        }
    }
    if (arguments != nullptr)
    {
        LocalFree(arguments);
    }

    int result = 0;
    if (update)
    {
        if (argumentCount != 4 || gameProcessId == 0 || updatePath.empty())
        {
            ShowError(nullptr, L"The Klyro update command is invalid.");
            result = 1;
        }
        else
        {
            result = RunUpdate(gameProcessId, updatePath);
        }
    }
    else if (uninstall)
    {
        std::vector<PayloadFile> files;
        std::wstring error;
        if (!LoadPayload(files, error) || !UninstallKlyro(files, error))
        {
            ShowError(nullptr, error);
            result = 1;
        }
    }
    else
    {
        result = RunInstaller(instance, showCommand);
    }

    ScheduleTemporaryUpdateInstallerCleanup();

    if (SUCCEEDED(comResult))
    {
        CoUninitialize();
    }
    return result;
}
