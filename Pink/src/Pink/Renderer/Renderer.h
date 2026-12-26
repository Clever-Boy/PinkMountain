#pragma once

// Renderer.h — static facade: engine POLICY (Lesson 7).
// The rest of the engine talks to Renderer, never to a backend class.
// Facade = WHAT the engine wants ("begin the frame"); RendererAPI = HOW a
// specific GPU does it. Merging them would force every backend author to
// re-derive frame-order decisions.

#include "Pink/Core/Core.h"
#include "Pink/Renderer/RendererAPI.h"

namespace Pink {

class Shader;      // Lesson 8
class VertexArray; // Lesson 9

class PINK_API Renderer
{
public:
    static void Init();    // Create() the backend, call its Init()
    static void Shutdown();

    static void BeginFrame(const Vec4& clearColor); // SetClearColor + Clear
    static void Clear(); // color + depth, on the currently bound target (depth passes need this too)
    static void OnWindowResize(uint32_t width, uint32_t height);
    static void SetDepthTest(bool enabled); // Lesson 14: post passes run with depth off
    static void SetBlendMode(BlendMode mode);   // Lesson 22: particles
    static void SetDepthWrite(bool enabled);    // Lesson 22: particles

    // Lesson 9: the one call game code makes per drawable — bind the
    // program, bind the geometry description, issue the draw.
    static void Submit(const Ref<Shader>& shader, const Ref<VertexArray>& vertexArray);

    // Lesson 22: one call, many copies. The VAO must carry an instanced
    // buffer (divisor-1 attributes) or every copy draws identically.
    static void SubmitInstanced(const Ref<Shader>& shader,
                                const Ref<VertexArray>& vertexArray,
                                uint32_t instanceCount);

    static RendererAPIType GetAPI() { return RendererAPI::GetAPI(); }

private:
    static Scope<RendererAPI> s_RendererAPI;
};

}
