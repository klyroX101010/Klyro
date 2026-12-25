#include "UpdateChecker.h"
#include "CrashLog.h"

#ifdef _WIN32

#ifndef CPPHTTPLIB_OPENSSL_SUPPORT
#define CPPHTTPLIB_OPENSSL_SUPPORT
#endif
#include <httplib.h>

#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <commctrl.h>
#include <dwmapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifndef KLYRO_CLIENT_VERSION
#define KLYRO_CLIENT_VERSION "0.0.0"
#endif

namespace
{
constexpr wchar_t kWindowClassName[] = L"KlyroUpdateWindow";
constexpr int kCancelButton = 101;
constexpr int kProgressControl = 102;
constexpr UINT kUpdateFoundMessage = WM_APP + 1;
constexpr UINT kWorkerFinishedMessage = WM_APP + 2;
constexpr UINT_PTR kAutoCloseTimer = 1;
constexpr UINT_PTR kMarqueeTimer = 2;
// Matches the palette in client/src/UI/UiKit.h.
constexpr COLORREF kBackgroundColor = RGB(9, 11, 16);
constexpr COLORREF kSurfaceColor = RGB(19, 23, 31);
constexpr COLORREF kSurfaceRaisedColor = RGB(26, 31, 40);
constexpr COLORREF kSurfaceHoverColor = RGB(33, 39, 51);
constexpr COLORREF kFieldColor = RGB(12, 15, 21);
constexpr COLORREF kBorderColor = RGB(34, 41, 55);
constexpr COLORREF kBorderSoftColor = RGB(26, 31, 42);
constexpr COLORREF kAccentColor = RGB(82, 139, 255);
constexpr COLORREF kAccentHoverColor = RGB(107, 159, 255);
constexpr COLORREF kPrimaryTextColor = RGB(237, 242, 250);
constexpr COLORREF kSoftTextColor = RGB(189, 199, 217);
constexpr COLORREF kMutedTextColor = RGB(133, 148, 173);
constexpr COLORREF kFaintTextColor = RGB(92, 105, 128);

using Version = std::array<unsigned int, 3>;

enum class UpdateOutcome
{
    NoUpdate,
    Ready,
    Failed,
    Cancelled
};

struct UpdateState
{
    HWND window = nullptr;
    HWND brand = nullptr;
    HWND brandDetail = nullptr;
    HWND heading = nullptr;
    HWND detail = nullptr;
    HWND status = nullptr;
    HWND progress = nullptr;
    HWND cancelButton = nullptr;
    int progressOffset = 0;
    bool progressActive = true;
    std::atomic_bool cancelRequested{false};
    std::atomic_bool workerFinished{false};
    std::mutex mutex;
    std::wstring latestVersion;
    std::wstring failureMessage;
    std::filesystem::path installerPath;
    UpdateOutcome outcome = UpdateOutcome::NoUpdate;
};

HFONT g_headingFont = nullptr;
HFONT g_bodyFont = nullptr;
HFONT g_smallFont = nullptr;
HFONT g_logoFont = nullptr;
HBRUSH g_backgroundBrush = nullptr;
HBRUSH g_surfaceBrush = nullptr;

bool ParseVersion(const std::string& text, Version& version)
{
    std::size_t start = 0;
    for (std::size_t index = 0; index < version.size(); ++index)
    {
        const std::size_t end = index + 1 == version.size()
            ? text.size()
            : text.find('.', start);
        if (end == std::string::npos || end == start)
        {
            return false;
        }
        const auto result = std::from_chars(text.data() + start, text.data() + end,
            version[index]);
        if (result.ec != std::errc{} || result.ptr != text.data() + end)
        {
            return false;
        }
        start = end + 1;
    }
    return start == text.size() + 1;
}

bool ToWide(const std::string& value, std::wstring& result)
{
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
        value.c_str(), -1, nullptr, 0);
    if (length <= 0)
    {
        return false;
    }
    std::vector<wchar_t> buffer(static_cast<std::size_t>(length));
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.c_str(), -1,
            buffer.data(), length) != length)
    {
        return false;
    }
    result.assign(buffer.data());
    return true;
}

void LogUpdateFailure(const char* message)
{
    OutputDebugStringA(message);
    OutputDebugStringA("\n");
}

void FinishWorker(UpdateState& state, UpdateOutcome outcome)
{
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        state.outcome = outcome;
    }
    state.workerFinished.store(true);
    PostMessageW(state.window, kWorkerFinishedMessage, 0, 0);
}

void SetFailureMessage(UpdateState& state, std::wstring message)
{
    std::lock_guard<std::mutex> lock(state.mutex);
    state.failureMessage = std::move(message);
}

bool ParseHttpsUrl(const std::string& url, std::string& host, std::string& path)
{
    constexpr char scheme[] = "https://";
    if (url.rfind(scheme, 0) != 0)
        return false;

    const std::size_t hostStart = sizeof(scheme) - 1;
    const std::size_t pathStart = url.find('/', hostStart);
    if (pathStart == std::string::npos)
        return false;

    host = url.substr(hostStart, pathStart - hostStart);
    path = url.substr(pathStart);
    return host == "github.com" ||
        host == "release-assets.githubusercontent.com" ||
        host == "objects.githubusercontent.com";
}

void DeleteTemporaryInstaller(const std::filesystem::path& installerPath)
{
    if (installerPath.empty())
        return;

    DeleteFileW(installerPath.c_str());
    RemoveDirectoryW(installerPath.parent_path().c_str());
}

bool ExtractReleaseTag(const std::string& html, std::string& tag)
{
    constexpr char marker[] = "/releases/tag/";
    const std::size_t markerPosition = html.find(marker);
    if (markerPosition == std::string::npos)
        return false;

    const std::size_t tagStart = markerPosition + sizeof(marker) - 1;
    std::size_t tagEnd = html.find_first_of("\"'<#?", tagStart);
    if (tagEnd == std::string::npos)
        tagEnd = html.size();
    if (tagEnd > tagStart)
    {
        tag = html.substr(tagStart, tagEnd - tagStart);
        return true;
    }
    return false;
}

bool ParseSha256Hex(const std::string& text, std::string& hash)
{
    std::size_t start = 0;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF
        && static_cast<unsigned char>(text[1]) == 0xBB
        && static_cast<unsigned char>(text[2]) == 0xBF)
    {
        start = 3;
    }
    while (start < text.size() && (text[start] == ' ' || text[start] == '\t'
        || text[start] == '\r' || text[start] == '\n'))
    {
        ++start;
    }
    if (text.size() - start < 64)
    {
        return false;
    }
    hash.clear();
    hash.reserve(64);
    for (std::size_t index = 0; index < 64; ++index)
    {
        const char character = text[start + index];
        if ((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f'))
        {
            hash.push_back(character);
        }
        else if (character >= 'A' && character <= 'F')
        {
            hash.push_back(static_cast<char>(character - 'A' + 'a'));
        }
        else
        {
            return false;
        }
    }
    return true;
}

bool ComputeSha256Hex(const std::string& data, std::string& hash)
{
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
    {
        return false;
    }
    BCRYPT_HASH_HANDLE hashHandle = nullptr;
    NTSTATUS status = BCryptCreateHash(algorithm, &hashHandle, nullptr, 0, nullptr, 0, 0);
    if (status < 0)
    {
        BCryptCloseAlgorithmProvider(algorithm, 0);
        return false;
    }
    bool ok = BCryptHashData(hashHandle,
        reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),
        static_cast<ULONG>(data.size()), 0) >= 0;
    unsigned char digest[32]{};
    if (ok)
    {
        ok = BCryptFinishHash(hashHandle, digest, static_cast<ULONG>(sizeof(digest)), 0) >= 0;
    }
    BCryptDestroyHash(hashHandle);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!ok)
    {
        return false;
    }
    static constexpr char kHexDigits[] = "0123456789abcdef";
    hash.clear();
    hash.reserve(64);
    for (const unsigned char byte : digest)
    {
        hash.push_back(kHexDigits[byte >> 4]);
        hash.push_back(kHexDigits[byte & 0x0fu]);
    }
    return true;
}

bool DownloadExpectedHash(const std::string& releaseTag, UpdateState& state,
    std::string& expectedHash, std::wstring& error)
{
    const std::string url =
        "https://github.com/klyrox101010/klyro/releases/download/" +
        releaseTag + "/Klyro-Setup.exe.sha256";
    std::string host;
    std::string path;
    if (!ParseHttpsUrl(url, host, path))
    {
        error = L"GitHub returned an unsupported update checksum URL.";
        return false;
    }
    std::string checksumText;
    for (int redirect = 0; redirect <= 3; ++redirect)
    {
        if (state.cancelRequested.load())
        {
            error = L"The update was canceled.";
            return false;
        }
        httplib::SSLClient http(host);
        http.set_connection_timeout(5, 0);
        http.set_read_timeout(15, 0);
        http.set_payload_max_length(4096);
        const httplib::Headers headers{
            {"Accept", "text/plain"},
            {"User-Agent", "Klyro-Updater"}
        };
        const auto response = http.Get(path, headers);
        if (!response)
        {
            error = L"Could not download the update checksum from GitHub. Check your connection and try again.";
            return false;
        }
        if (response->status == 301 || response->status == 302 ||
            response->status == 303 || response->status == 307 ||
            response->status == 308)
        {
            if (redirect == 3)
            {
                error = L"GitHub redirected the update checksum too many times.";
                return false;
            }
            const std::string location = response->get_header_value("Location");
            std::string redirectedUrl = location;
            if (!location.empty() && location.front() == '/')
                redirectedUrl = "https://" + host + location;
            if (!ParseHttpsUrl(redirectedUrl, host, path))
            {
                error = L"GitHub redirected the update checksum to an unsupported host.";
                return false;
            }
            continue;
        }
        if (response->status == 404)
        {
            error = L"The latest release does not include an update checksum.";
            return false;
        }
        if (response->status != 200)
        {
            error = L"GitHub rejected the update checksum download (HTTP " +
                std::to_wstring(response->status) + L").";
            return false;
        }
        checksumText = response->body;
        break;
    }
    if (checksumText.empty() || checksumText.size() > 4096
        || !ParseSha256Hex(checksumText, expectedHash))
    {
        error = L"The update checksum file is not valid.";
        return false;
    }
    return true;
}

bool DownloadInstaller(const std::string& url, const std::string& expectedHash,
    std::filesystem::path& installerPath, UpdateState& state, std::wstring& error)
{
    std::string host;
    std::string path;
    if (!ParseHttpsUrl(url, host, path))
    {
        error = L"GitHub returned an unsupported update download URL.";
        return false;
    }

    std::string installerData;
    for (int redirect = 0; redirect <= 3; ++redirect)
    {
        if (state.cancelRequested.load())
        {
            error = L"The update was canceled.";
            return false;
        }

        httplib::SSLClient http(host);
        http.set_connection_timeout(5, 0);
        http.set_read_timeout(60, 0);
        http.set_payload_max_length(32 * 1024 * 1024);
        const httplib::Headers headers{
            {"Accept", "application/octet-stream"},
            {"User-Agent", "Klyro-Updater"}
        };
        const auto response = http.Get(path, headers);
        if (!response)
        {
            error = L"Could not download the update from GitHub. Check your connection and try again.";
            return false;
        }
        if (response->status == 301 || response->status == 302 ||
            response->status == 303 || response->status == 307 ||
            response->status == 308)
        {
            if (redirect == 3)
            {
                error = L"GitHub redirected the update download too many times.";
                return false;
            }
            const std::string location = response->get_header_value("Location");
            std::string redirectedUrl = location;
            if (!location.empty() && location.front() == '/')
                redirectedUrl = "https://" + host + location;
            if (!ParseHttpsUrl(redirectedUrl, host, path))
            {
                error = L"GitHub redirected the update to an unsupported host.";
                return false;
            }
            continue;
        }
        if (response->status != 200)
        {
            error = L"GitHub rejected the installer download (HTTP " +
                std::to_wstring(response->status) + L").";
            return false;
        }
        if (response->body.size() < 2 ||
            response->body.size() > 32 * 1024 * 1024)
        {
            error = L"The downloaded installer has an invalid size.";
            return false;
        }
        installerData = response->body;
        break;
    }

    if (installerData.empty() || installerData[0] != 'M' || installerData[1] != 'Z')
    {
        error = L"The downloaded update is not a valid Windows installer.";
        return false;
    }

    std::string actualHash;
    if (!ComputeSha256Hex(installerData, actualHash) || actualHash != expectedHash)
    {
        error = L"The downloaded installer does not match the release checksum.";
        return false;
    }

    wchar_t tempDirectory[MAX_PATH]{};
    const DWORD directoryLength = GetTempPathW(MAX_PATH, tempDirectory);
    if (directoryLength == 0 || directoryLength >= MAX_PATH)
    {
        error = L"Windows could not locate a temporary folder for the installer.";
        return false;
    }
    wchar_t tempName[MAX_PATH]{};
    if (GetTempFileNameW(tempDirectory, L"Kly", 0, tempName) == 0)
    {
        error = L"Windows could not create a temporary installer file.";
        return false;
    }

    if (!DeleteFileW(tempName))
    {
        error = L"Windows could not prepare a temporary folder for the installer.";
        return false;
    }
    const std::filesystem::path installerDirectory(tempName);
    if (!CreateDirectoryW(tempName, nullptr))
    {
        error = L"Windows could not create a temporary folder for the installer.";
        return false;
    }
    installerPath = installerDirectory / L"Klyro-Setup.exe";
    std::ofstream installer(installerPath, std::ios::binary | std::ios::trunc);
    const bool writeSucceeded = installer &&
        static_cast<bool>(installer.write(installerData.data(),
            static_cast<std::streamsize>(installerData.size())));
    installer.close();
    if (!writeSucceeded || !installer)
    {
        DeleteTemporaryInstaller(installerPath);
        error = L"Windows could not save the downloaded installer.";
        return false;
    }
    return true;
}

void CheckForUpdates(UpdateState& state)
{
    httplib::SSLClient http("github.com");
    http.set_connection_timeout(3, 0);
    http.set_read_timeout(10, 0);
    http.set_follow_location(false);
    const httplib::Headers headers{
        {"Accept", "text/html"},
        {"User-Agent", "Klyro-Updater"}
    };
    const auto response = http.Get(
        "/klyrox101010/klyro/releases/latest", headers);
    if (state.cancelRequested.load())
    {
        FinishWorker(state, UpdateOutcome::Cancelled);
        return;
    }
    if (!response)
    {
        LogUpdateFailure("Klyro updater: could not check the latest GitHub release");
        SetFailureMessage(state,
            L"Could not check GitHub for updates. Check your connection and try again.");
        FinishWorker(state, UpdateOutcome::Failed);
        return;
    }
    if (response->status == 404)
    {
        FinishWorker(state, UpdateOutcome::NoUpdate);
        return;
    }
    std::string releaseTag;
    if (response->status == 301 || response->status == 302 ||
        response->status == 303 || response->status == 307 ||
        response->status == 308)
    {
        if (!ExtractReleaseTag(response->get_header_value("Location"), releaseTag))
        {
            LogUpdateFailure("Klyro updater: GitHub release redirect did not contain a release tag");
            SetFailureMessage(state, L"GitHub returned invalid update information.");
            FinishWorker(state, UpdateOutcome::Failed);
            return;
        }
    }
    else if (response->status == 200)
    {
        if (!ExtractReleaseTag(response->body, releaseTag))
        {
            LogUpdateFailure("Klyro updater: GitHub release page did not contain a release tag");
            SetFailureMessage(state, L"GitHub returned invalid update information.");
            FinishWorker(state, UpdateOutcome::Failed);
            return;
        }
    }
    else
    {
        LogUpdateFailure("Klyro updater: GitHub returned an unsuccessful release response");
        SetFailureMessage(state, L"GitHub could not provide update information.");
        FinishWorker(state, UpdateOutcome::Failed);
        return;
    }
    std::string latestTag = releaseTag;
    if (!latestTag.empty() && latestTag.front() == 'v')
    {
        latestTag.erase(latestTag.begin());
    }
    Version currentVersion{};
    Version latestVersion{};
    if (!ParseVersion(KLYRO_CLIENT_VERSION, currentVersion)
        || !ParseVersion(latestTag, latestVersion))
    {
        LogUpdateFailure("Klyro updater: release version is not a three-part version");
        SetFailureMessage(state, L"The latest release has an invalid version number.");
        FinishWorker(state, UpdateOutcome::Failed);
        return;
    }
    if (latestVersion <= currentVersion)
    {
        FinishWorker(state, UpdateOutcome::NoUpdate);
        return;
    }

    const std::string downloadUrl =
        "https://github.com/klyrox101010/klyro/releases/download/" +
        releaseTag + "/Klyro-Setup.exe";
    if (releaseTag.empty() || state.cancelRequested.load())
    {
        if (!state.cancelRequested.load())
            SetFailureMessage(state, L"The latest release does not contain a valid installer URL.");
        FinishWorker(state, state.cancelRequested.load()
            ? UpdateOutcome::Cancelled : UpdateOutcome::Failed);
        return;
    }

    std::wstring wideVersion;
    if (!ToWide(latestTag, wideVersion))
    {
        SetFailureMessage(state, L"The latest release version could not be displayed.");
        FinishWorker(state, UpdateOutcome::Failed);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        state.latestVersion = std::move(wideVersion);
    }
    PostMessageW(state.window, kUpdateFoundMessage, 0, 0);

    std::string expectedHash;
    std::wstring downloadError;
    if (!DownloadExpectedHash(releaseTag, state, expectedHash, downloadError))
    {
        if (!state.cancelRequested.load())
            SetFailureMessage(state, std::move(downloadError));
        FinishWorker(state, state.cancelRequested.load()
            ? UpdateOutcome::Cancelled : UpdateOutcome::Failed);
        return;
    }
    std::filesystem::path installerPath;
    if (!DownloadInstaller(downloadUrl, expectedHash, installerPath, state, downloadError))
    {
        if (!state.cancelRequested.load())
            SetFailureMessage(state, std::move(downloadError));
        FinishWorker(state, state.cancelRequested.load()
            ? UpdateOutcome::Cancelled : UpdateOutcome::Failed);
        return;
    }
    if (state.cancelRequested.load())
    {
        DeleteTemporaryInstaller(installerPath);
        FinishWorker(state, UpdateOutcome::Cancelled);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        state.installerPath = std::move(installerPath);
    }
    FinishWorker(state, UpdateOutcome::Ready);
}

void SetControlFont(HWND control, HFONT font)
{
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
}

HWND CreateText(HWND parent, const wchar_t* text, int x, int y, int width, int height,
    HFONT font)
{
    HWND control = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE,
        x, y, width, height, parent, nullptr, GetModuleHandleW(nullptr), nullptr);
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

void DrawProgressTrack(const DRAWITEMSTRUCT& item, int offset, bool active)
{
    const RECT track = item.rcItem;
    const int trackHeight = static_cast<int>(track.bottom - track.top);
    FillRect(item.hDC, &track, g_surfaceBrush);
    FillRoundedRect(item.hDC, track, std::max(1, trackHeight / 2), kFieldColor,
        kBorderColor);
    if (!active)
        return;
    const RECT inner{track.left + 1, track.top + 1, track.right - 1, track.bottom - 1};
    const int innerWidth = static_cast<int>(inner.right - inner.left);
    if (innerWidth <= 0)
        return;
    const int segment = std::max(48, innerWidth / 4);
    const int start = inner.left - segment + offset;
    const int clipLeft = std::max<int>(inner.left, start);
    const int clipRight = std::min<int>(inner.right, start + segment);
    if (clipRight <= clipLeft)
        return;
    const int saved = SaveDC(item.hDC);
    IntersectClipRect(item.hDC, clipLeft, inner.top, clipRight, inner.bottom);
    const int innerHeight = static_cast<int>(inner.bottom - inner.top);
    FillRoundedRect(item.hDC, inner, std::max(1, innerHeight / 2), kAccentColor,
        kAccentColor);
    RestoreDC(item.hDC, saved);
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
        glyph = kPrimaryTextColor;
    }
    if (disabled)
    {
        fill = kSurfaceRaisedColor;
        border = kBorderSoftColor;
        glyph = kFaintTextColor;
    }
    FillRect(item.hDC, &item.rcItem, g_backgroundBrush);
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

void ShowFailure(UpdateState& state, const wchar_t* message)
{
    klyro::CrashLog::WriteError(L"Update",
        message != nullptr ? std::wstring(message) : L"Unknown update error");
    SetWindowTextW(state.heading, L"Couldn't complete the update");
    SetWindowTextW(state.detail, L"Klyro can still start with the installed version.");
    SetWindowTextW(state.status, message);
    SetWindowTextW(state.cancelButton, L"Start Klyro");
    EnableWindow(state.cancelButton, TRUE);
    state.progressActive = false;
    KillTimer(state.window, kMarqueeTimer);
    InvalidateRect(state.progress, nullptr, FALSE);
    InvalidateRect(state.cancelButton, nullptr, FALSE);
    if (state.window != nullptr && IsWindow(state.window))
    {
        SetFocus(state.cancelButton);
    }
    SetTimer(state.window, kAutoCloseTimer, 7000, nullptr);
}

LRESULT CALLBACK UpdateWindowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* state = reinterpret_cast<UpdateState*>(
        GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        state = static_cast<UpdateState*>(create->lpCreateParams);
        state->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    }

    switch (message)
    {
    case WM_CREATE:
        state->brand = CreateText(window, L"Klyro", 82, 24, 200, 32, g_logoFont);
        state->brandDetail = CreateText(window, L"Desktop updater", 82, 54, 200, 18,
            g_smallFont);
        state->heading = CreateText(window, L"Checking for updates", 28, 92, 464, 30,
            g_headingFont);
        state->detail = CreateText(window, L"Checking for the latest Klyro version...",
            28, 126, 464, 20, g_bodyFont);
        state->status = CreateText(window, L"Please wait while Klyro checks for updates.",
            46, 172, 428, 20, g_smallFont);
        state->progress = CreateWindowExW(0, L"STATIC", nullptr,
            WS_CHILD | WS_VISIBLE | SS_OWNERDRAW, 46, 204, 428, 10, window,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kProgressControl)),
            GetModuleHandleW(nullptr), nullptr);
        state->cancelButton = CreateWindowW(L"BUTTON", L"Cancel",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | BS_DEFPUSHBUTTON | WS_TABSTOP,
            394, 252, 98, 32,
            window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCancelButton)),
            GetModuleHandleW(nullptr), nullptr);
        SetControlFont(state->cancelButton, g_bodyFont);
        SetTimer(window, kMarqueeTimer, 30, nullptr);
        return 0;

    case kUpdateFoundMessage:
    {
        std::wstring version;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            version = state->latestVersion;
        }
        SetWindowTextW(state->heading, L"Update available");
        SetWindowTextW(state->detail, (L"Klyro version " + version + L" is ready to install.").c_str());
        SetWindowTextW(state->status, L"Downloading update...");
        return 0;
    }

    case WM_COMMAND:
        if (LOWORD(wParam) == IDCANCEL)
        {
            PostMessageW(window, WM_CLOSE, 0, 0);
            return 0;
        }
        if (LOWORD(wParam) == IDOK
            || (LOWORD(wParam) == kCancelButton && HIWORD(wParam) == BN_CLICKED))
        {
            if (LOWORD(wParam) == IDOK && !IsWindowEnabled(state->cancelButton))
            {
                return 0;
            }
            if (state->workerFinished.load())
            {
                DestroyWindow(window);
            }
            else
            {
                state->cancelRequested.store(true);
                SetWindowTextW(state->status, L"Canceling update...");
                EnableWindow(state->cancelButton, FALSE);
                InvalidateRect(state->cancelButton, nullptr, FALSE);
            }
            return 0;
        }
        break;

    case WM_CLOSE:
        if (state->workerFinished.load())
        {
            DestroyWindow(window);
        }
        else
        {
            state->cancelRequested.store(true);
            SetWindowTextW(state->status, L"Canceling update...");
            EnableWindow(state->cancelButton, FALSE);
            InvalidateRect(state->cancelButton, nullptr, FALSE);
        }
        return 0;

    case WM_DRAWITEM:
    {
        const auto* item = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (item == nullptr)
            return TRUE;
        if (item->CtlID == kProgressControl)
        {
            DrawProgressTrack(*item, state != nullptr ? state->progressOffset : 0,
                state != nullptr && state->progressActive);
            return TRUE;
        }
        if (item->CtlID == kCancelButton)
        {
            DrawOwnerButton(*item, g_bodyFont,
                state != nullptr && state->workerFinished.load());
            return TRUE;
        }
        break;
    }

    case WM_TIMER:
        if (wParam == kAutoCloseTimer)
        {
            KillTimer(window, kAutoCloseTimer);
            DestroyWindow(window);
            return 0;
        }
        if (wParam == kMarqueeTimer)
        {
            if (state != nullptr && state->progress != nullptr)
            {
                RECT progress{ };
                GetClientRect(state->progress, &progress);
                const int innerWidth = static_cast<int>(progress.right - progress.left) - 2;
                if (innerWidth > 0)
                {
                    const int segment = std::max(48, innerWidth / 4);
                    state->progressOffset = (state->progressOffset + 6)
                        % (innerWidth + segment);
                }
                InvalidateRect(state->progress, nullptr, FALSE);
            }
            return 0;
        }
        break;

    case WM_PAINT:
    {
        PAINTSTRUCT paint{};
        HDC deviceContext = BeginPaint(window, &paint);
        RECT client{};
        GetClientRect(window, &client);
        FillRect(deviceContext, &client, g_backgroundBrush);
        RECT tile{28, 22, 70, 64};
        FillRoundedRect(deviceContext, tile, 10, kAccentColor, kAccentColor);
        SetBkMode(deviceContext, TRANSPARENT);
        SetTextColor(deviceContext, RGB(255, 255, 255));
        SelectObject(deviceContext, g_logoFont);
        DrawTextW(deviceContext, L"K", -1, &tile,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        const RECT card{28, 156, 492, 236};
        FillRoundedRect(deviceContext, card, 14, kSurfaceColor, kBorderColor);
        EndPaint(window, &paint);
        return 0;
    }

    case WM_CTLCOLORSTATIC:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        const HWND control = reinterpret_cast<HWND>(lParam);
        SetBkMode(deviceContext, TRANSPARENT);
        if (control == state->status)
        {
            SetTextColor(deviceContext, kSoftTextColor);
            return reinterpret_cast<LRESULT>(g_surfaceBrush);
        }
        if (control == state->brandDetail)
            SetTextColor(deviceContext, kMutedTextColor);
        else if (control == state->detail)
            SetTextColor(deviceContext, kSoftTextColor);
        else
            SetTextColor(deviceContext, kPrimaryTextColor);
        return reinterpret_cast<LRESULT>(g_backgroundBrush);
    }

    case WM_ERASEBKGND:
    {
        RECT client{};
        GetClientRect(window, &client);
        FillRect(reinterpret_cast<HDC>(wParam), &client, g_backgroundBrush);
        return 1;
    }

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}
}

bool CheckForUpdatesAndLaunch()
{
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_PROGRESS_CLASS};
    if (!InitCommonControlsEx(&controls))
    {
        LogUpdateFailure("Klyro updater: could not initialize progress controls");
        return false;
    }
    g_headingFont = CreateFontW(20, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_bodyFont = CreateFontW(14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_smallFont = CreateFontW(13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_logoFont = CreateFontW(24, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_backgroundBrush = CreateSolidBrush(kBackgroundColor);
    g_surfaceBrush = CreateSolidBrush(kSurfaceColor);

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = UpdateWindowProcedure;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    windowClass.hbrBackground = g_backgroundBrush;
    windowClass.lpszClassName = kWindowClassName;
    if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
    {
        LogUpdateFailure("Klyro updater: could not register its update window");
        DeleteObject(g_headingFont);
        DeleteObject(g_bodyFont);
        DeleteObject(g_smallFont);
        DeleteObject(g_logoFont);
        DeleteObject(g_backgroundBrush);
        DeleteObject(g_surfaceBrush);
        g_headingFont = nullptr;
        g_bodyFont = nullptr;
        g_smallFont = nullptr;
        g_logoFont = nullptr;
        g_backgroundBrush = nullptr;
        g_surfaceBrush = nullptr;
        return false;
    }

    UpdateState state;
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    RECT bounds{0, 0, 520, 300};
    AdjustWindowRect(&bounds, style, FALSE);
    const int width = bounds.right - bounds.left;
    const int height = bounds.bottom - bounds.top;
    state.window = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_CONTROLPARENT, kWindowClassName,
        L"Klyro Update", style,
        (GetSystemMetrics(SM_CXSCREEN) - width) / 2,
        (GetSystemMetrics(SM_CYSCREEN) - height) / 2,
        width, height, nullptr, nullptr, GetModuleHandleW(nullptr), &state);
    if (state.window == nullptr)
    {
        LogUpdateFailure("Klyro updater: could not create its update window");
        DeleteObject(g_headingFont);
        DeleteObject(g_bodyFont);
        DeleteObject(g_smallFont);
        DeleteObject(g_logoFont);
        DeleteObject(g_backgroundBrush);
        DeleteObject(g_surfaceBrush);
        g_headingFont = nullptr;
        g_bodyFont = nullptr;
        g_smallFont = nullptr;
        g_logoFont = nullptr;
        g_backgroundBrush = nullptr;
        g_surfaceBrush = nullptr;
        return false;
    }
    ApplyDarkTitleBar(state.window);

    ShowWindow(state.window, SW_SHOWNORMAL);
    SetFocus(state.cancelButton);
    UpdateWindow(state.window);
    std::thread worker(CheckForUpdates, std::ref(state));

    bool launchInstaller = false;
    bool finished = false;
    MSG message{};
    while (!finished && GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        if (message.message == kWorkerFinishedMessage
            && message.hwnd == state.window)
        {
            worker.join();
            UpdateOutcome outcome;
            std::filesystem::path installerPath;
            std::wstring failureMessage;
            {
                std::lock_guard<std::mutex> lock(state.mutex);
                outcome = state.outcome;
                installerPath = state.installerPath;
                failureMessage = state.failureMessage;
            }
            if (outcome == UpdateOutcome::Ready && !state.cancelRequested.load())
            {
                SetWindowTextW(state.heading, L"Installing update");
                SetWindowTextW(state.status, L"Preparing the installer...");
                wchar_t executablePath[MAX_PATH];
                const DWORD length = GetModuleFileNameW(
                    nullptr, executablePath, MAX_PATH);
                if (length == 0 || length >= MAX_PATH)
                {
                    DeleteTemporaryInstaller(installerPath);
                    ShowFailure(state, L"Could not locate Klyro. Starting the current version.");
                    continue;
                }
                const std::filesystem::path installDirectory =
                    std::filesystem::path(executablePath).parent_path();
                const std::wstring parameters = L"/update "
                    + std::to_wstring(GetCurrentProcessId()) + L" \""
                    + installDirectory.native() + L"\"";
                const HINSTANCE launchResult = ShellExecuteW(nullptr, L"open",
                    installerPath.c_str(), parameters.c_str(), nullptr, SW_HIDE);
                if (reinterpret_cast<INT_PTR>(launchResult) > 32)
                {
                    launchInstaller = true;
                    DestroyWindow(state.window);
                    finished = true;
                    continue;
                }
                DeleteTemporaryInstaller(installerPath);
                const std::wstring launchError =
                    L"Windows could not launch setup (error " +
                    std::to_wstring(reinterpret_cast<INT_PTR>(launchResult)) +
                    L"). Starting Klyro.";
                ShowFailure(state, launchError.c_str());
            }
            else if (outcome == UpdateOutcome::Failed)
            {
                ShowFailure(state, failureMessage.empty()
                    ? L"The update could not be downloaded. Klyro will start with the installed version."
                    : failureMessage.c_str());
            }
            else
            {
                DestroyWindow(state.window);
                finished = true;
            }
            continue;
        }
        if (IsDialogMessageW(state.window, &message))
        {
            continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
        if (message.message == WM_QUIT)
        {
            finished = true;
        }
    }

    if (worker.joinable())
    {
        state.cancelRequested.store(true);
        worker.join();
    }
    if (!launchInstaller && !state.installerPath.empty())
    {
        DeleteTemporaryInstaller(state.installerPath);
    }
    if (state.window != nullptr && IsWindow(state.window))
    {
        DestroyWindow(state.window);
    }
    DeleteObject(g_headingFont);
    DeleteObject(g_bodyFont);
    DeleteObject(g_smallFont);
    DeleteObject(g_logoFont);
    DeleteObject(g_backgroundBrush);
    DeleteObject(g_surfaceBrush);
    g_headingFont = nullptr;
    g_bodyFont = nullptr;
    g_smallFont = nullptr;
    g_logoFont = nullptr;
    g_backgroundBrush = nullptr;
    g_surfaceBrush = nullptr;
    return launchInstaller;
}

#else

bool CheckForUpdatesAndLaunch()
{
    return false;
}

#endif
