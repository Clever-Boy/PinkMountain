// OpenGLBuffer.cpp — the OpenGL buffer implementations (Lesson 9).

#include "Pink/Renderer/OpenGL/OpenGLBuffer.h"

// ── glad lives ONLY in this .cpp. This is the leak-prevention rule. ──
#include <glad/gl.h>

#include "Pink/Core/Assert.h"

namespace Pink {

// ---------------------------------------------------------------------------
// VertexBuffer
// ---------------------------------------------------------------------------

OpenGLVertexBuffer::OpenGLVertexBuffer(float* vertices, uint32_t size)
    : m_Size(size)
{
    glGenBuffers(1, &m_RendererID);
    glBindBuffer(GL_ARRAY_BUFFER, m_RendererID);
    // COPIES the data to the GPU. Your CPU-side array may go out of scope
    // after this call — the driver owns its own copy now.
    // GL_STATIC_DRAW is a promise: "written once, read many times." The
    // driver parks the buffer in the fastest VRAM on the strength of it.
    glBufferData(GL_ARRAY_BUFFER, size, vertices, GL_STATIC_DRAW);
}

// Lesson 22: the dynamic twin. nullptr data = "allocate, don't copy";
// GL_DYNAMIC_DRAW is the opposite promise from STATIC: "rewritten often,
// read often" — the driver keeps this in memory the CPU can stream into.
OpenGLVertexBuffer::OpenGLVertexBuffer(uint32_t size)
    : m_Size(size)
{
    glGenBuffers(1, &m_RendererID);
    glBindBuffer(GL_ARRAY_BUFFER, m_RendererID);
    glBufferData(GL_ARRAY_BUFFER, size, nullptr, GL_DYNAMIC_DRAW);
}

void OpenGLVertexBuffer::SetData(const void* data, uint32_t size, uint32_t offset)
{
    // Bounds are an assert, not a clamp: writing past the allocation is a
    // caller bug, and GL would silently drop it (GL_INVALID_VALUE) while
    // the screen shows last frame's particles — a miserable debug.
    PM_CORE_ASSERT(offset + size <= m_Size, "VertexBuffer::SetData past end of buffer");
    glBindBuffer(GL_ARRAY_BUFFER, m_RendererID);
    if (offset == 0 && size <= m_Size)
    {
        // ORPHANING: re-specifying the storage tells the driver "the old
        // contents are dead" — it hands us fresh memory instead of making
        // the CPU wait for the GPU to finish reading last frame's copy.
        // Skipping this is the classic dynamic-buffer stall.
        glBufferData(GL_ARRAY_BUFFER, m_Size, nullptr, GL_DYNAMIC_DRAW);
    }
    glBufferSubData(GL_ARRAY_BUFFER, offset, size, data);
}

OpenGLVertexBuffer::~OpenGLVertexBuffer()
{
    glDeleteBuffers(1, &m_RendererID);
}

void OpenGLVertexBuffer::Bind() const   { glBindBuffer(GL_ARRAY_BUFFER, m_RendererID); }
void OpenGLVertexBuffer::Unbind() const { glBindBuffer(GL_ARRAY_BUFFER, 0); }

// ---------------------------------------------------------------------------
// IndexBuffer
// ---------------------------------------------------------------------------

OpenGLIndexBuffer::OpenGLIndexBuffer(uint32_t* indices, uint32_t count)
    : m_Count(count)
{
    glGenBuffers(1, &m_RendererID);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_RendererID);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, count * sizeof(uint32_t), indices, GL_STATIC_DRAW);
}

OpenGLIndexBuffer::~OpenGLIndexBuffer()
{
    glDeleteBuffers(1, &m_RendererID);
}

void OpenGLIndexBuffer::Bind() const   { glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_RendererID); }
void OpenGLIndexBuffer::Unbind() const { glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0); }

}
