#pragma once

// Buffer.h — vertex/index buffer abstractions + the layout system (Lesson 9).
//
// The layout system is the heart of this lesson: a BufferLayout turns a C++
// vertex struct's memory layout into a declarative description the backend
// walks with glVertexAttribPointer. Offsets and stride are COMPUTED, never
// hand-written — hand-written offsets drift the moment someone adds an
// attribute, and the result is silently corrupt geometry (no error, just
// garbage on screen).
//
// Ref<T> comes from Pink/Core/Core.h — no local redefinition.

#include "Pink/Core/Core.h"
#include "Pink/Core/Assert.h"

#include <vector>
#include <string>
#include <initializer_list>

namespace Pink {

enum class ShaderDataType
{
    None = 0, Float, Float2, Float3, Float4, Mat3, Mat4, Int, Int2, Int3, Int4, Bool
};

static uint32_t ShaderDataTypeSize(ShaderDataType type)
{
    switch (type)
    {
        case ShaderDataType::Float:   return 4;
        case ShaderDataType::Float2:  return 4 * 2;
        case ShaderDataType::Float3:  return 4 * 3;
        case ShaderDataType::Float4:  return 4 * 4;
        case ShaderDataType::Mat3:    return 4 * 3 * 3;
        case ShaderDataType::Mat4:    return 4 * 4 * 4;
        case ShaderDataType::Int:     return 4;
        case ShaderDataType::Int2:    return 4 * 2;
        case ShaderDataType::Int3:    return 4 * 3;
        case ShaderDataType::Int4:    return 4 * 4;
        case ShaderDataType::Bool:    return 1;
        case ShaderDataType::None:    break;
    }
    PM_CORE_ASSERT(false, "Unknown ShaderDataType!");
    return 0;
}

struct BufferElement
{
    std::string Name;
    ShaderDataType Type;
    uint32_t Size;
    size_t Offset;
    bool Normalized;
    // Lesson 22: instanced attributes advance once per INSTANCE, not once
    // per vertex (glVertexAttribDivisor). This one bool is the whole
    // difference between "draw this quad 1,000 times, each copy reading
    // its own position" and 1,000 draw calls.
    bool Instanced = false;

    BufferElement() = default;

    BufferElement(ShaderDataType type, const std::string& name, bool normalized = false,
                  bool instanced = false)
        : Name(name), Type(type), Size(ShaderDataTypeSize(type)), Offset(0),
          Normalized(normalized), Instanced(instanced)
    {
    }

    uint32_t GetComponentCount() const
    {
        switch (Type)
        {
            case ShaderDataType::Float:   return 1;
            case ShaderDataType::Float2:  return 2;
            case ShaderDataType::Float3:  return 3;
            case ShaderDataType::Float4:  return 4;
            case ShaderDataType::Mat3:    return 3 * 3;
            case ShaderDataType::Mat4:    return 4 * 4;
            case ShaderDataType::Int:     return 1;
            case ShaderDataType::Int2:    return 2;
            case ShaderDataType::Int3:    return 3;
            case ShaderDataType::Int4:    return 4;
            case ShaderDataType::Bool:    return 1;
            case ShaderDataType::None:    break;
        }
        PM_CORE_ASSERT(false, "Unknown ShaderDataType!");
        return 0;
    }
};

class BufferLayout
{
public:
    BufferLayout() = default;

    BufferLayout(std::initializer_list<BufferElement> elements)
        : m_Elements(elements)
    {
        CalculateOffsetsAndStride();
    }

    uint32_t GetStride() const { return m_Stride; }
    const std::vector<BufferElement>& GetElements() const { return m_Elements; }

    std::vector<BufferElement>::iterator begin() { return m_Elements.begin(); }
    std::vector<BufferElement>::iterator end() { return m_Elements.end(); }
    std::vector<BufferElement>::const_iterator begin() const { return m_Elements.begin(); }
    std::vector<BufferElement>::const_iterator end() const { return m_Elements.end(); }

private:
    void CalculateOffsetsAndStride()
    {
        size_t offset = 0;
        m_Stride = 0;
        for (auto& element : m_Elements)
        {
            element.Offset = offset;
            offset += element.Size;
            m_Stride += element.Size;
        }
    }

private:
    std::vector<BufferElement> m_Elements;
    uint32_t m_Stride = 0;
};

class PINK_API VertexBuffer
{
public:
    virtual ~VertexBuffer() = default;

    virtual void Bind() const = 0;
    virtual void Unbind() const = 0;

    virtual void SetLayout(const BufferLayout& layout) = 0;
    virtual const BufferLayout& GetLayout() const = 0;

    // Lesson 22: rewrite (part of) a dynamic buffer. The particle system
    // re-uploads its instance array every frame through this call.
    virtual void SetData(const void* data, uint32_t size, uint32_t offset = 0) = 0;

    static Ref<VertexBuffer> Create(float* vertices, uint32_t size);
    // Lesson 22: allocate `size` bytes with NO initial data, marked
    // dynamic — the buffer you intend to rewrite every frame.
    static Ref<VertexBuffer> Create(uint32_t size);
};

class PINK_API IndexBuffer
{
public:
    virtual ~IndexBuffer() = default;

    virtual void Bind() const = 0;
    virtual void Unbind() const = 0;

    virtual uint32_t GetCount() const = 0;

    static Ref<IndexBuffer> Create(uint32_t* indices, uint32_t count);
};

}
