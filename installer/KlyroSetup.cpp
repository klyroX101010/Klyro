#include <windows.h>
#include <commctrl.h>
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
constexpr COLORREF kPanelColor = RGB(17, 26, 44);
constexpr COLORREF kWindowColor = RGB(244, 246, 250);
constexpr COLORREF kTextColor = RGB(20, 33, 58);
constexpr COLORREF kMutedColor = RGB(76, 88, 107);

struct PayloadFile
{
    std::wstring relativePath;
    const BYTE* data;
    std::size_t size;
};

HWND g_window = nullptr;
HWND g_pathInput = nullptr;
HWND g_statusLabel = nullptr;
HWND g_progressBar = nullptr;
HFONT g_titleFont = nullptr;
HFONT g_bodyFont = nullptr;
HFONT g_smallFont = nullptr;
HBRUSH g_windowBrush = nullptr;
HBRUSH g_panelBrush = nullptr;
bool g_updateMode = false;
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
    if (g_progressBar != nullptr)
    {
        SendMessageW(g_progressBar, PBM_SETPOS, static_cast<WPARAM>(progress), 0);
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

LRESULT CALLBACK WindowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
    {
        if (g_updateMode)
        {
            CreateText(window, L"KLYRO", 35, 103, 205, 48, 0, g_titleFont);
            CreateText(window, L"DESKTOP CLIENT", 38, 151, 200, 24, 0, g_bodyFont);
            CreateText(window, L"Keeping your client current.", 38, 203, 205, 44,
                0, g_smallFont);
            CreateText(window, L"Installing Klyro update", 280, 48, 250, 38,
                0, g_titleFont);
            CreateText(window, L"Updating the game files...", 280, 112, 250, 22,
                0, g_bodyFont);
            g_statusLabel = CreateText(window, L"Preparing the update...", 280, 145,
                250, 22, kStatusLabel, g_smallFont);
            g_progressBar = CreateWindowExW(0, PROGRESS_CLASSW, nullptr,
                WS_CHILD | WS_VISIBLE, 280, 177, 250, 14, window,
                reinterpret_cast<HMENU>(kProgressBar), GetModuleHandleW(nullptr), nullptr);
            SendMessageW(g_progressBar, PBM_SETRANGE32, 0, 100);
            HWND launch = CreateWindowW(L"BUTTON", L"Start Klyro",
                WS_CHILD | BS_PUSHBUTTON | WS_TABSTOP, 388, 214, 142, 34,
                window, reinterpret_cast<HMENU>(kUpdateLaunchButton),
                GetModuleHandleW(nullptr), nullptr);
            SetControlFont(launch, g_bodyFont);
            return 0;
        }

        CreateText(window, L"KLYRO", 35, 115, 205, 48, 0, g_titleFont);
        CreateText(window, L"DESKTOP CLIENT", 38, 164, 200, 24, 0, g_bodyFont);
        CreateText(window, L"Your games, friends, and account.", 38, 247, 205, 44, 0, g_smallFont);
        CreateText(window, L"Welcome to Klyro", 278, 42, 300, 38, 0, g_titleFont);
        CreateText(window, L"Install the Klyro desktop client", 280, 91, 300, 24, 0, g_bodyFont);
        CreateText(window, L"Install location", 280, 143, 300, 20, 0, g_bodyFont);
        g_pathInput = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 280, 169, 262, 30, window,
            reinterpret_cast<HMENU>(kInstallPath), GetModuleHandleW(nullptr), nullptr);
        SetControlFont(g_pathInput, g_bodyFont);
        HWND browse = CreateWindowW(L"BUTTON", L"Browse", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            550, 169, 70, 30, window, reinterpret_cast<HMENU>(kBrowseButton),
            GetModuleHandleW(nullptr), nullptr);
        SetControlFont(browse, g_bodyFont);
        CreateWindowW(L"BUTTON", L"Create a desktop shortcut", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX
                | WS_TABSTOP, 280, 217, 300, 24, window,
            reinterpret_cast<HMENU>(kDesktopShortcut), GetModuleHandleW(nullptr), nullptr);
        CreateWindowW(L"BUTTON", L"Launch Klyro when setup finishes", WS_CHILD | WS_VISIBLE
                | BS_AUTOCHECKBOX | WS_TABSTOP, 280, 248, 320, 24, window,
            reinterpret_cast<HMENU>(kLaunchClient), GetModuleHandleW(nullptr), nullptr);
        SendDlgItemMessageW(window, kDesktopShortcut, BM_SETCHECK, BST_CHECKED, 0);
        SendDlgItemMessageW(window, kLaunchClient, BM_SETCHECK, BST_CHECKED, 0);
        g_statusLabel = CreateText(window, L"Ready to install.", 280, 291, 330, 22,
            kStatusLabel, g_smallFont);
        g_progressBar = CreateWindowExW(0, PROGRESS_CLASSW, nullptr, WS_CHILD | WS_VISIBLE,
            280, 318, 340, 12, window, reinterpret_cast<HMENU>(kProgressBar),
            GetModuleHandleW(nullptr), nullptr);
        SendMessageW(g_progressBar, PBM_SETRANGE32, 0, 100);
        HWND install = CreateWindowW(L"BUTTON", L"Install Klyro", WS_CHILD | WS_VISIBLE
                | BS_DEFPUSHBUTTON | WS_TABSTOP, 478, 347, 142, 38, window,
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
            ShowWindow(GetDlgItem(window, kUpdateLaunchButton), SW_SHOW);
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
            ShowWindow(GetDlgItem(window, kUpdateLaunchButton), SW_SHOW);
            return 0;
        }

        wchar_t executablePath[MAX_PATH];
        const DWORD executableLength = GetModuleFileNameW(nullptr, executablePath, MAX_PATH);
        if (executableLength > 0 && executableLength < MAX_PATH)
        {
            MoveFileExW(executablePath, nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        }
        DestroyWindow(window);
        return 0;
    }

    case WM_COMMAND:
        if (g_updateMode && LOWORD(wParam) == kUpdateLaunchButton)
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
        if (LOWORD(wParam) == kBrowseButton)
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
        if (LOWORD(wParam) == kInstallButton)
        {
            EnableWindow(reinterpret_cast<HWND>(lParam), FALSE);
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
                EnableWindow(reinterpret_cast<HWND>(lParam), TRUE);
                EnableWindow(g_pathInput, TRUE);
                EnableWindow(GetDlgItem(window, kBrowseButton), TRUE);
                EnableMenuItem(GetSystemMenu(window, FALSE), SC_CLOSE, MF_BYCOMMAND | MF_ENABLED);
                return 0;
            }
            std::vector<PayloadFile> files;
            std::wstring error;
            if (!LoadPayload(files, error)
                || !InstallKlyro(fs::path(pathText),
                    SendDlgItemMessageW(window, kDesktopShortcut, BM_GETCHECK, 0, 0) == BST_CHECKED,
                    files, error))
            {
                SetStatus(L"Setup could not complete.", 0);
                ShowError(window, error);
                EnableWindow(reinterpret_cast<HWND>(lParam), TRUE);
                EnableWindow(g_pathInput, TRUE);
                EnableWindow(GetDlgItem(window, kBrowseButton), TRUE);
                EnableMenuItem(GetSystemMenu(window, FALSE), SC_CLOSE, MF_BYCOMMAND | MF_ENABLED);
                return 0;
            }
            const bool launchClient =
                SendDlgItemMessageW(window, kLaunchClient, BM_GETCHECK, 0, 0) == BST_CHECKED;
            if (launchClient)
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

    case WM_CTLCOLORSTATIC:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        const HWND control = reinterpret_cast<HWND>(lParam);
        RECT rectangle{};
        GetWindowRect(control, &rectangle);
        MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&rectangle), 2);
        if (rectangle.left < 255)
        {
            SetTextColor(deviceContext, RGB(255, 255, 255));
            SetBkColor(deviceContext, kPanelColor);
            return reinterpret_cast<LRESULT>(g_panelBrush);
        }
        SetTextColor(deviceContext, control == g_statusLabel ? kMutedColor : kTextColor);
        SetBkColor(deviceContext, kWindowColor);
        return reinterpret_cast<LRESULT>(g_windowBrush);
    }

    case WM_ERASEBKGND:
    {
        RECT client{};
        GetClientRect(window, &client);
        RECT panel = client;
        panel.right = 255;
        FillRect(reinterpret_cast<HDC>(wParam), &client, g_windowBrush);
        FillRect(reinterpret_cast<HDC>(wParam), &panel, g_panelBrush);
        return 1;
    }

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
    g_titleFont = CreateFontW(26, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_bodyFont = CreateFontW(16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_smallFont = CreateFontW(14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_windowBrush = CreateSolidBrush(kWindowColor);
    g_panelBrush = CreateSolidBrush(kPanelColor);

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
    g_window = CreateWindowExW(0, windowClass.lpszClassName,
        g_updateMode ? L"Klyro Update" : L"Klyro Setup",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, bounds.right - bounds.left, bounds.bottom - bounds.top,
        nullptr, nullptr, instance, nullptr);
    if (g_window == nullptr)
    {
        ShowError(nullptr, ErrorMessage(L"Could not open Klyro Setup"));
        return 1;
    }
    ShowWindow(g_window, showCommand);
    UpdateWindow(g_window);
    if (g_updateMode)
    {
        PostMessageW(g_window, kInstallUpdateMessage, 0, 0);
    }

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    DeleteObject(g_titleFont);
    DeleteObject(g_bodyFont);
    DeleteObject(g_smallFont);
    DeleteObject(g_windowBrush);
    DeleteObject(g_panelBrush);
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

    if (SUCCEEDED(comResult))
    {
        CoUninitialize();
    }
    return result;
}
