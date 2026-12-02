#pragma once

// ImGuiLayer.h — the Dear ImGui UI layer (Lesson 17).
//
// WHAT THIS IS: a thin engine-owned wrapper around Dear ImGui (ocornut/imgui,
// https://github.com/ocornut/imgui) plus its two standard backends:
//   - platform backend: imgui_impl_glfw.cpp   (input, windowing, timing)
//   - renderer backend: imgui_impl_opengl3.cpp (turns ImDrawData into GL calls)
//
// WHY A WRAPPER AND NOT "JUST CALL IMGUI": the engine already owns the window
// (Lesson 6), the GL context (Lesson 7) and the frame order (Lesson 2).
// ImGui needs all three, in the right order, exactly once per frame. The
// layer is the single place that knows the order; game code only ever calls
// Begin() / draws widgets / End(), and the Sandbox's panels never touch a
// backend function directly. When the Vulkan backend arrives (capstone),
// only this layer and its backend files change — the panels don't.
//
// THE LAZY-INIT RULE (read this before "fixing" it): the layer is a
// Lesson-3 SubSystem, and subsystems initialize BEFORE Renderer::Init()
// (Lesson 7: gladLoadGL) in Application::Run. But ImGui_ImplOpenGL3_Init
// issues real GL calls — with glad not yet loaded, those calls go through
// null function pointers. So the context + backends are created LAZILY, on
// the first Begin() of the first frame, when the loop has already run
// Renderer::Init() and a context is current. The alternative — moving
// Renderer::Init() before subsystem init — would reorder Lesson 7's
// documented startup sequence for one layer's convenience. Lazy init is
// the smaller lie.
//
// FRAME ORDER (the Lesson-14 invariant, enforced here): Application calls
// OnImGuiRender() AFTER OnRender() and BEFORE SwapBuffers(). The UI draws
// straight to the DEFAULT framebuffer — after the composite pass has
// already tone-mapped the scene. UI rendered before the composite would
// get tone-mapped and look washed out. If you ever see the editor looking
// grey and flat, check this order first.
//
// INPUT ARBITRATION: ImGui consumes mouse/keyboard events through its
// backends, but our Lesson-6 Input class still polls the same hardware.
// Both can be true at once: dragging on a panel would ALSO orbit the
// camera. WantsMouseCapture()/WantsKeyboardCapture() expose ImGui's
// io.WantCaptureMouse/WantCaptureKeyboard so the Sandbox gates its own
// input on them. One frame of lag: OnUpdate runs BEFORE OnImGuiRender each
// frame, so the capture flags describe LAST frame's UI — imperceptible
// for a drag, and the standard immediate-mode reality, not a bug.

#include "Pink/Core/Core.h"
#include "Pink/Core/SubSystem.h"

namespace Pink {

class PINK_API ImGuiLayer : public SubSystem
{
public:
    // Begin a UI frame: backends' NewFrame + ImGui::NewFrame. Everything
    // between Begin() and End() is widget code. Must be called exactly
    // once per frame, after the 3D passes, before SwapBuffers.
    void Begin();
    // Finish the UI frame: ImGui::Render + draw the command lists into
    // the currently-bound framebuffer (the screen — see the ordering
    // invariant above; PostProcess::Execute unbinds its display target
    // before this runs).
    void End();

    // Input arbitration for the client (see header comment). True while
    // the mouse/keyboard is over an ImGui window or widget.
    bool WantsMouseCapture() const;
    bool WantsKeyboardCapture() const;

    void OnShutdown() override;
    int GetInitPriority() const override { return 300; } // last in, first out

private:
    void EnsureInitialized(); // lazy init — see the header comment

    bool m_Initialized = false;
};

}
