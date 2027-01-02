#include "Window.h"

#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <iostream>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>

namespace
{
LRESULT CALLBACK CustomFrameProc(HWND handle, UINT message, WPARAM wParam,
                                 LPARAM lParam, UINT_PTR subclassId,
                                 DWORD_PTR suppressBorder)
{
    // Removing WS_CAPTION leaves the top sizing frame, which Windows paints as a
    // white strip. Let the client area cover it. Maximized windows keep the
    // default inset, otherwise the title bar would end up off screen.
    if (message == WM_NCCALCSIZE && wParam == TRUE && !IsZoomed(handle))
    {
        auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
        const LONG top = params->rgrc[0].top;
        const LRESULT result = DefSubclassProc(handle, message, wParam, lParam);
        params->rgrc[0].top = top;
        return result;
    }
    // The top edge is now client area, so report it as a resize handle ourselves.
    if (message == WM_NCHITTEST && !IsZoomed(handle))
    {
        const LRESULT hit = DefSubclassProc(handle, message, wParam, lParam);
        RECT bounds{};
        if (!GetWindowRect(handle, &bounds))
            return hit;
        const int y = static_cast<short>(HIWORD(lParam));
        const int border = GetSystemMetrics(SM_CYSIZEFRAME) +
                           GetSystemMetrics(SM_CXPADDEDBORDER);
        if (y >= bounds.top + border)
            return hit;
        if (hit == HTLEFT)
            return HTTOPLEFT;
        if (hit == HTRIGHT)
            return HTTOPRIGHT;
        return hit == HTCLIENT ? HTTOP : hit;
    }
    if (suppressBorder && message == WM_NCPAINT)
        return 0;
    if (suppressBorder && message == WM_NCACTIVATE)
        return TRUE;
    if (message == WM_NCDESTROY)
        RemoveWindowSubclass(handle, CustomFrameProc, subclassId);
    return DefSubclassProc(handle, message, wParam, lParam);
}
}
#endif

Window::Window(int width, int height, const char* title)
{
    if (!glfwInit())
    {
        std::cerr << "Failed to start GLFW\n";
        return;
    }
    m_OwnsGlfw = true;

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_SAMPLES, 8);

    m_Handle = glfwCreateWindow(width, height, title, nullptr, nullptr);
    if (!m_Handle)
    {
        std::cerr << "Failed to create window\n";
        glfwTerminate();
        m_OwnsGlfw = false;
        return;
    }

#ifdef _WIN32
    HWND nativeHandle = glfwGetWin32Window(m_Handle);
    LONG_PTR style = GetWindowLongPtrW(nativeHandle, GWL_STYLE);
    style &= ~static_cast<LONG_PTR>(WS_CAPTION);
    SetWindowLongPtrW(nativeHandle, GWL_STYLE, style);
    const COLORREF noBorder = DWMWA_COLOR_NONE;
    const HRESULT borderResult = DwmSetWindowAttribute(
        nativeHandle, DWMWA_BORDER_COLOR, &noBorder, sizeof(noBorder));
    if (FAILED(borderResult))
    {
        std::cerr << "DWM border color is unavailable (HRESULT 0x"
                  << std::hex << borderResult << std::dec << ")\n";
        const DWMNCRENDERINGPOLICY policy = DWMNCRP_DISABLED;
        const HRESULT policyResult = DwmSetWindowAttribute(
            nativeHandle, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
        if (FAILED(policyResult))
            std::cerr << "Failed to disable DWM non-client rendering (HRESULT 0x"
                      << std::hex << policyResult << std::dec << ")\n";
    }
    // Installed before SWP_FRAMECHANGED so the frame is recalculated through it.
    if (!SetWindowSubclass(nativeHandle, CustomFrameProc, 1, FAILED(borderResult)))
        std::cerr << "Failed to install the custom frame handler (error "
                  << GetLastError() << ")\n";
    if (!SetWindowPos(nativeHandle, nullptr, 0, 0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                          SWP_NOACTIVATE | SWP_FRAMECHANGED))
        std::cerr << "Failed to refresh the Windows window frame (error "
                  << GetLastError() << ")\n";
    if (!RedrawWindow(nativeHandle, nullptr, nullptr,
                      RDW_INVALIDATE | RDW_FRAME | RDW_UPDATENOW))
        std::cerr << "Failed to redraw the Windows window frame (error "
                  << GetLastError() << ")\n";
#endif

    glfwMakeContextCurrent(m_Handle);
    glfwSwapInterval(1);
    glfwSetWindowUserPointer(m_Handle, this);
    // The window's X button (and Alt+F4) raise this event. Give the cursor back and
    // tell the main loop to stop; everything is then shut down in order after the loop.
    glfwSetWindowCloseCallback(m_Handle, [](GLFWwindow* handle)
    {
        glfwSetInputMode(handle, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
        glfwSetWindowShouldClose(handle, GLFW_TRUE);
    });
    glfwSetCharCallback(m_Handle, [](GLFWwindow* handle, unsigned int codepoint)
    {
        if (auto* window = static_cast<Window*>(glfwGetWindowUserPointer(handle)))
            window->AppendTypedText(codepoint);
    });
    glfwSetDropCallback(m_Handle, [](GLFWwindow* handle, int count,
                                     const char** paths)
    {
        auto* window = static_cast<Window*>(glfwGetWindowUserPointer(handle));
        if (!window)
            return;
        window->m_DroppedFiles.clear();
        if (count < 1 || count > 16)
            return;
        for (int i = 0; i < count; ++i)
        {
            if (!paths[i])
                continue;
            std::size_t length = 0;
            while (length <= 32768 && paths[i][length] != '\0')
                ++length;
            if (length > 0 && length <= 32768)
                window->m_DroppedFiles.emplace_back(paths[i], length);
        }
    });
    glfwSetScrollCallback(m_Handle, [](GLFWwindow* handle, double, double yOffset)
    {
        if (auto* window = static_cast<Window*>(glfwGetWindowUserPointer(handle)))
            window->m_ScrollDelta += static_cast<float>(yOffset);
    });

    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress))
    {
        std::cerr << "Failed to load OpenGL functions\n";
        glfwDestroyWindow(m_Handle);
        m_Handle = nullptr;
        return;
    }

    glEnable(GL_MULTISAMPLE);
    GLint sampleBuffers = 0;
    GLint samples = 0;
    glGetIntegerv(GL_SAMPLE_BUFFERS, &sampleBuffers);
    glGetIntegerv(GL_SAMPLES, &samples);
    if (sampleBuffers == 0 || samples == 0)
        std::cerr << "Multisample anti-aliasing is unavailable\n";
    else
        std::cout << "Multisample anti-aliasing: " << samples << "x\n";
}

Window::~Window()
{
    if (m_Handle)
    {
        // No callback may run into a half-destroyed Window.
        glfwSetWindowCloseCallback(m_Handle, nullptr);
        glfwSetCharCallback(m_Handle, nullptr);
        glfwSetScrollCallback(m_Handle, nullptr);
        glfwSetDropCallback(m_Handle, nullptr);
        glfwSetWindowUserPointer(m_Handle, nullptr);
        glfwDestroyWindow(m_Handle);
        m_Handle = nullptr;
    }
    if (m_OwnsGlfw)
        glfwTerminate();
}

bool Window::IsValid() const { return m_Handle != nullptr; }
bool Window::ShouldClose() const { return !m_Handle || glfwWindowShouldClose(m_Handle); }
void Window::Close() { if (m_Handle) glfwSetWindowShouldClose(m_Handle, GLFW_TRUE); }
void Window::SwapBuffers() { glfwSwapBuffers(m_Handle); }
void Window::PollEvents() { glfwPollEvents(); }

bool Window::HandleChromeInput(float x, float y, bool pressed, bool down,
                               int width, int height)
{
#ifdef _WIN32
    const float scale = static_cast<float>(height) / 720.0f;
    const float barHeight = 38.0f * scale;
    if (y < 0.0f || y >= barHeight)
        return false;

    if (!down)
        return true;

    const float buttonWidth = 46.0f * scale;
    const float buttonMinX = static_cast<float>(width) - buttonWidth * 3.0f;
    const float buttonMaxX = static_cast<float>(width) - buttonWidth * 2.0f;
    const float buttonCloseX = static_cast<float>(width) - buttonWidth;
    if (pressed)
    {
        if (x >= buttonCloseX)
        {
            Close();
        }
        else if (x >= buttonMaxX)
        {
            HWND nativeHandle = glfwGetWin32Window(m_Handle);
            ShowWindow(nativeHandle, IsZoomed(nativeHandle) ? SW_RESTORE : SW_MAXIMIZE);
        }
        else if (x >= buttonMinX)
        {
            ShowWindow(glfwGetWin32Window(m_Handle), SW_MINIMIZE);
        }
        else
        {
            const unsigned long long now = GetTickCount64();
            if (m_LastChromeClick != 0 &&
                now - m_LastChromeClick <= GetDoubleClickTime())
            {
                HWND nativeHandle = glfwGetWin32Window(m_Handle);
                ShowWindow(nativeHandle, IsZoomed(nativeHandle) ? SW_RESTORE : SW_MAXIMIZE);
                m_LastChromeClick = 0;
            }
            else
            {
                m_LastChromeClick = now;
                HWND nativeHandle = glfwGetWin32Window(m_Handle);
                ReleaseCapture();
                SendMessageW(nativeHandle, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            }
        }
    }
    return true;
#else
    (void)x;
    (void)y;
    (void)pressed;
    (void)down;
    (void)width;
    (void)height;
    return false;
#endif
}

bool Window::IsKeyDown(int key) const
{
    return glfwGetKey(m_Handle, key) == GLFW_PRESS;
}

glm::vec2 Window::GetMouseDelta()
{
    double x, y;
    glfwGetCursorPos(m_Handle, &x, &y);

    if (m_FirstMouse)
    {
        m_LastMouseX = x;
        m_LastMouseY = y;
        m_FirstMouse = false;
    }

    glm::vec2 delta(static_cast<float>(x - m_LastMouseX),
                    static_cast<float>(y - m_LastMouseY));
    m_LastMouseX = x;
    m_LastMouseY = y;
    return delta;
}

float Window::ConsumeScrollDelta()
{
    float delta = m_ScrollDelta;
    m_ScrollDelta = 0.0f;
    return delta;
}

void Window::SetCursorCaptured(bool captured)
{
    glfwSetInputMode(m_Handle, GLFW_CURSOR,
                     captured ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    m_FirstMouse = true;
}

glm::vec2 Window::GetMousePosition() const
{
    double x, y;
    glfwGetCursorPos(m_Handle, &x, &y);
    int windowWidth, windowHeight;
    int framebufferWidth, framebufferHeight;
    glfwGetWindowSize(m_Handle, &windowWidth, &windowHeight);
    glfwGetFramebufferSize(m_Handle, &framebufferWidth, &framebufferHeight);
    if (windowWidth > 0)
        x *= static_cast<double>(framebufferWidth) / windowWidth;
    if (windowHeight > 0)
        y *= static_cast<double>(framebufferHeight) / windowHeight;
    return glm::vec2(static_cast<float>(x), static_cast<float>(y));
}

void Window::AppendTypedText(unsigned int codepoint)
{
    if (codepoint < 128)
        m_TypedText.push_back(static_cast<char>(codepoint));
}

std::string Window::ConsumeTypedText()
{
    std::string text = std::move(m_TypedText);
    m_TypedText.clear();
    return text;
}

std::vector<std::string> Window::ConsumeDroppedFiles()
{
    std::vector<std::string> files = std::move(m_DroppedFiles);
    m_DroppedFiles.clear();
    return files;
}

void Window::SetClipboard(const std::string& text)
{
    if (m_Handle)
        glfwSetClipboardString(m_Handle, text.c_str());
}

std::string Window::GetClipboard() const
{
    if (!m_Handle)
        return {};
    const char* text = glfwGetClipboardString(m_Handle);
    return text ? std::string(text) : std::string();
}

int Window::GetWidth() const
{
    int width, height;
    glfwGetFramebufferSize(m_Handle, &width, &height);
    return width;
}

int Window::GetHeight() const
{
    int width, height;
    glfwGetFramebufferSize(m_Handle, &width, &height);
    return height;
}

float Window::GetAspect() const
{
    const int height = GetHeight();
    return height > 0 ? static_cast<float>(GetWidth()) / static_cast<float>(height) : 1.0f;
}

bool Window::IsMouseButtonDown(int button) const
{
    return glfwGetMouseButton(m_Handle, button) == GLFW_PRESS;
}
