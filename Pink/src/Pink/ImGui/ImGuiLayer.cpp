// ImGuiLayer.cpp — Dear ImGui, wired into the Pink frame (Lesson 17).
//
// The two backend files (imgui_impl_glfw.cpp, imgui_impl_opengl3.cpp) are
// compiled as part of the `imgui` library target (see Pink/CMakeLists.txt).
// This file only drives them. The backends are used UNMODIFIED — copying
// them into our tree and editing them is how engines end up unable to
// upgrade ImGui. If a backend misbehaves, the fix belongs upstream or in
// this layer's configuration, not in a forked backend file.

#include "Pink/ImGui/ImGuiLayer.h"
#include "Pink/Core/Application.h"
#include "Pink/Core/Log.h"
#include "Pink/Platform/Window.h"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <GLFW/glfw3.h> // GLFWwindow* — the platform backend needs the real type

namespace Pink {

void ImGuiLayer::Begin()
{
    EnsureInitialized();

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
}

void ImGuiLayer::End()
{
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

bool ImGuiLayer::WantsMouseCapture() const
{
    return m_Initialized && ImGui::GetIO().WantCaptureMouse;
}

bool ImGuiLayer::WantsKeyboardCapture() const
{
    return m_Initialized && ImGui::GetIO().WantCaptureKeyboard;
}

void ImGuiLayer::OnShutdown()
{
    if (!m_Initialized)
        return;
    // Shutdown order mirrors init, and it runs while the GL context is
    // still alive: subsystem shutdown happens inside Application::Run,
    // before the Window (and its context) is destroyed.
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    m_Initialized = false;
}

void ImGuiLayer::EnsureInitialized()
{
    if (m_Initialized)
        return;

    // This runs on the first Begin() — i.e. after Renderer::Init() has
    // loaded glad (see the lazy-init rule in the header). If this assert
    // ever fires, the frame order changed; do NOT move the init earlier.
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard; // keyboard nav
    // Docking has shipped in ImGui's master branch since 1.90 — it is a
    // RUNTIME opt-in, not a separate branch any more. Without this flag
    // DockSpace() silently does nothing and every panel floats.
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

    ImGui::StyleColorsDark();
    // Small editor-appropriate tweaks: square corners, no window padding
    // inside the dockspace host (the panels provide their own spacing).
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0f;
    style.WindowBorderSize = 0.0f;

    // The engine owns the window; the platform backend needs the raw
    // GLFW handle. GetNativeHandle() is the sanctioned escape hatch
    // (Lesson 6) — this is exactly the use it exists for.
    GLFWwindow* window =
        static_cast<GLFWwindow*>(Application::Get().GetWindow().GetNativeHandle());

    // install_callbacks = true: the backend CHAINS our existing GLFW
    // callbacks (resize, scroll, keys — Lesson 6/11) instead of replacing
    // them. The scroll callback that feeds Input::TakeScrollOffset keeps
    // working; ImGui just also sees the events.
    ImGui_ImplGlfw_InitForOpenGL(window, true);

    // GLSL version must match the context: our window requests GL 3.3
    // core (Lesson 7) and our shaders are #version 330 core (Lesson 8).
    ImGui_ImplOpenGL3_Init("#version 330 core");

    m_Initialized = true;
    PM_CORE_INFO("ImGui initialized (Dear ImGui {})", IMGUI_VERSION);
}

}
