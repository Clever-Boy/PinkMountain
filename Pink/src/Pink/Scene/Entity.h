#pragma once

// Entity.h — the entity handle (Lesson 16).
//
// An Entity is NOT an object. It is a 32-bit HANDLE — a packed
// (index, generation) pair:
//
//   bits 0..23  : index into the registry's entity table (16.7M max)
//   bits 24..31 : generation, bumped every time the index is recycled
//
// WHY a generation rides along: the registry recycles indices. Without it,
// destroying entity #5 and creating a new entity that reuses index 5 would
// make every stale handle to the old #5 silently point at the new one —
// the classic use-after-free, wearing a disguise. With the generation in
// the handle, the old handle (index 5, gen 0) and the new entity (index 5,
// gen 1) are DIFFERENT values, and every lookup compares the full 32 bits.
// A stale handle fails loudly instead of corrupting quietly.
//
// EnTT does exactly this (its `entt::entity` is the same packed idea);
// Unity's DOTS and Flecs use the same trick under different names. The
// bit split is ours: 24+8 is simple and 16.7M live entities is far beyond
// anything this engine will hold. Index 0xFFFFFF is reserved — it is the
// null entity's index, so the registry never hands it out.

#include <cstdint>

namespace Pink {

class Entity
{
public:
    static constexpr uint32_t kIndexBits = 24;
    static constexpr uint32_t kIndexMask = (1u << kIndexBits) - 1; // 0x00FFFFFF
    static constexpr uint32_t kNullId = 0xFFFFFFFF; // index 0xFFFFFF + generation 0xFF

    Entity() : m_Id(kNullId) {}
    explicit Entity(uint32_t id) : m_Id(id) {}

    uint32_t GetIndex() const { return m_Id & kIndexMask; }
    uint32_t GetGeneration() const { return m_Id >> kIndexBits; }
    uint32_t GetId() const { return m_Id; }

    bool IsValid() const { return m_Id != kNullId; }

    bool operator==(const Entity& other) const { return m_Id == other.m_Id; }
    bool operator!=(const Entity& other) const { return m_Id != other.m_Id; }
    bool operator<(const Entity& other) const { return m_Id < other.m_Id; }

    static Entity Null() { return Entity{}; }

private:
    uint32_t m_Id;
};

}
