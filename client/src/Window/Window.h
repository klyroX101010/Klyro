#pragma once

#include <glm/glm.hpp>
#include <string>
#include <vector>

struct GLFWwindow;

class Window
{
public:
    Window(int width, int height, const char* title);
    ~Window();

    bool IsValid() const;
    bool ShouldClose() const;
    void Close();
    void SwapBuffers();
    void PollEvents();
    bool HandleChromeInput(float x, float y, bool pressed, bool down,
                           int width, int height);

    bool IsKeyDown(int key) const;
    bool IsMouseButtonDown(int button) const;
    glm::vec2 GetMouseDelta();
    float ConsumeScrollDelta();
    void SetCursorCaptured(bool captured);
    glm::vec2 GetMousePosition() const;
    void AppendTypedText(unsigned int codepoint);
    std::string ConsumeTypedText();
    std::vector<std::string> ConsumeDroppedFiles();
    void SetClipboard(const std::string& text);
    std::string GetClipboard() const;

    int GetWidth() const;
    int GetHeight() const;
    float GetAspect() const;

private:
    GLFWwindow* m_Handle = nullptr;
    bool m_OwnsGlfw = false;   // true once glfwInit() succeeded, so we know to glfwTerminate()
    double m_LastMouseX = 0.0;
    double m_LastMouseY = 0.0;
    bool m_FirstMouse = true;
    float m_ScrollDelta = 0.0f;
    std::string m_TypedText;
    std::vector<std::string> m_DroppedFiles;
#ifdef _WIN32
    unsigned long long m_LastChromeClick = 0;
#endif
};
