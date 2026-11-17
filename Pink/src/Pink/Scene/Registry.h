#pragma once

// Registry.h — the ECS registry: entities + sparse-set component pools (Lesson 16).
//
// THE SHAPE OF THE LESSON: one component type = one pool, and one pool is a
// SPARSE SET. Three arrays per component type T:
//
//   m_Sparse : indexed by ENTITY INDEX -> position in the dense arrays
//              (grows on demand; kInvalid = "this entity has no T")
//   m_Dense  : the entities that HAVE a T, packed with NO gaps
//   m_Data   : the T values, parallel to m_Dense (m_Data[i] belongs to m_Dense[i])
//
// The sparse set is the whole trick, so here it is in one paragraph:
// to test whether entity E has component T, read m_Sparse[E.index] —
// that is a candidate dense position — then check m_Dense[position] == E.
// The double check is the invariant that makes the structure safe: a stale
// sparse entry (left over from a destroyed entity, or pointing at a slot
// that swap-remove has since refilled with a different entity) fails the
// second test, because the dense slot now holds a different packed id.
// Removing a component is a swap-remove on the dense arrays (last element
// moves into the hole, its sparse entry is fixed up), so iteration stays
// packed and cache-friendly and add/remove stay O(1) with no migration.
//
// WHY SPARSE SETS AND NOT ARCHETYPES (the Lesson-16 decision):
// archetypes (Unity DOTS, Flecs) group entities by their full component
// signature into tables — iterating "all entities with A+B" is a straight
// linear scan of one table, the fastest possible query. The price: adding
// or removing ONE component migrates the entity between tables (memcpy the
// whole row), and the table count explodes combinatorially with component
// types. Sparse sets (EnTT, and this engine) keep one pool per component
// type: add/remove is O(1) with no migration, and a query iterates the
// SMALLEST pool and tests membership in the others — slightly slower per
// query, far simpler to build, and the right default for a teaching engine.
// When to switch: when profiling (Lesson: Tracy) shows query time dominating
// a frame. Until then, simplicity wins.
//
// WHY TYPE-ERASED POOLS: the registry cannot know the component types at
// compile time (Sandbox invents new ones). Each pool is a SparseSet<T>
// behind an IPool interface, keyed by std::type_index in a hash map.
// The cost is one virtual call per Contains() in a view's inner loop —
// measurable, but not the bottleneck at this engine's scale, and the
// Lesson-17 stretch task (or the capstone) can replace it with a
// per-type-id integer key and a flat vector of pools.

#include "Pink/Core/Assert.h"
#include "Pink/Core/Core.h"
#include "Pink/Scene/Entity.h"

#include <typeindex>
#include <unordered_map>
#include <vector>

namespace Pink {

// Type-erased face of a component pool. The registry destroys entities by
// walking every pool and calling Remove — it never needs to know T.
class IPool
{
public:
    virtual ~IPool() = default;
    virtual bool Contains(Entity entity) const = 0;
    virtual void Remove(Entity entity) = 0;
    virtual size_t Size() const = 0;
    virtual const std::vector<Entity>& DenseEntities() const = 0;
};

template<typename T>
class SparseSet : public IPool
{
public:
    bool Contains(Entity entity) const override
    {
        uint32_t index = entity.GetIndex();
        if (index >= m_Sparse.size())
            return false;
        uint32_t denseIndex = m_Sparse[index];
        if (denseIndex == kInvalid || denseIndex >= m_Dense.size())
            return false;
        // Full packed-id compare: the generation is what kills stale handles.
        return m_Dense[denseIndex] == entity;
    }

    void Remove(Entity entity) override
    {
        PM_CORE_ASSERT(Contains(entity), "Removing a component the entity doesn't have");
        uint32_t denseIndex = m_Sparse[entity.GetIndex()];
        uint32_t lastIndex = static_cast<uint32_t>(m_Dense.size()) - 1;

        // Swap-remove: the last element moves into the hole so the dense
        // arrays stay packed. Its sparse entry is fixed up to the new spot.
        if (denseIndex != lastIndex)
        {
            m_Dense[denseIndex] = m_Dense[lastIndex];
            m_Data[denseIndex] = std::move(m_Data[lastIndex]);
            m_Sparse[m_Dense[denseIndex].GetIndex()] = denseIndex;
        }
        m_Dense.pop_back();
        m_Data.pop_back();
        // Clear the entry: Contains() would also fail the double check
        // without this, but an explicit invalid is cheaper to reason about.
        m_Sparse[entity.GetIndex()] = kInvalid;
    }

    size_t Size() const override { return m_Dense.size(); }
    const std::vector<Entity>& DenseEntities() const override { return m_Dense; }

    template<typename... Args>
    T& Add(Entity entity, Args&&... args)
    {
        PM_CORE_ASSERT(!Contains(entity), "Component already exists on this entity");
        uint32_t index = entity.GetIndex();
        if (index >= m_Sparse.size())
            m_Sparse.resize(index + 1, kInvalid);
        m_Sparse[index] = static_cast<uint32_t>(m_Dense.size());
        m_Dense.push_back(entity);
        m_Data.emplace_back(std::forward<Args>(args)...);
        return m_Data.back();
    }

    T& Get(Entity entity)
    {
        PM_CORE_ASSERT(Contains(entity), "Getting a component the entity doesn't have");
        return m_Data[m_Sparse[entity.GetIndex()]];
    }

    const T& Get(Entity entity) const
    {
        PM_CORE_ASSERT(Contains(entity), "Getting a component the entity doesn't have");
        return m_Data[m_Sparse[entity.GetIndex()]];
    }

    // Direct dense-array access (parallel to DenseEntities) — the fast path
    // for a system that already has the dense index from the view.
    T& GetAt(size_t denseIndex) { return m_Data[denseIndex]; }
    const T& GetAt(size_t denseIndex) const { return m_Data[denseIndex]; }

private:
    static constexpr uint32_t kInvalid = 0xFFFFFFFF;

    std::vector<uint32_t> m_Sparse; // entity index -> dense position
    std::vector<Entity> m_Dense;    // entities with this component, packed
    std::vector<T> m_Data;          // components, parallel to m_Dense
};

class PINK_API Registry
{
public:
    Entity CreateEntity();
    void DestroyEntity(Entity entity);
    bool IsAlive(Entity entity) const;

    uint32_t GetEntityCount() const { return m_AliveCount; }

    template<typename T, typename... Args>
    T& AddComponent(Entity entity, Args&&... args)
    {
        PM_CORE_ASSERT(IsAlive(entity), "Adding a component to a dead or stale entity");
        return GetPool<T>()->Add(entity, std::forward<Args>(args)...);
    }

    template<typename T>
    void RemoveComponent(Entity entity)
    {
        PM_CORE_ASSERT(IsAlive(entity), "Removing a component from a dead or stale entity");
        // No-op when the entity doesn't have the component (or nobody does):
        // removing what isn't there is not an error, it's a no-op.
        if (auto* pool = FindPool<T>())
        {
            if (pool->Contains(entity))
                pool->Remove(entity);
        }
    }

    template<typename T>
    bool HasComponent(Entity entity) const
    {
        const auto* pool = GetPool<T>();
        return pool && pool->Contains(entity);
    }

    template<typename T>
    T& GetComponent(Entity entity)
    {
        PM_CORE_ASSERT(IsAlive(entity), "Getting a component from a dead or stale entity");
        auto* pool = FindPool<T>();
        PM_CORE_ASSERT(pool, "Getting a component type nobody has yet");
        return pool->Get(entity);
    }

    template<typename T>
    const T& GetComponent(Entity entity) const
    {
        PM_CORE_ASSERT(IsAlive(entity), "Getting a component from a dead or stale entity");
        const auto* pool = GetPool<T>();
        PM_CORE_ASSERT(pool, "Getting a component type nobody has yet");
        return pool->Get(entity);
    }

    // Pool lookup. Non-const creates the pool on demand (first Add of a
    // type); const returns nullptr when nobody has the component yet —
    // that is how View knows the query is empty.
    template<typename T>
    SparseSet<T>* GetPool()
    {
        std::type_index type = typeid(T);
        auto it = m_Pools.find(type);
        if (it == m_Pools.end())
        {
            auto pool = CreateScope<SparseSet<T>>();
            SparseSet<T>* ptr = pool.get();
            m_Pools.emplace(type, std::move(pool));
            return ptr;
        }
        return static_cast<SparseSet<T>*>(it->second.get());
    }

    template<typename T>
    const SparseSet<T>* GetPool() const
    {
        auto it = m_Pools.find(std::type_index(typeid(T)));
        if (it == m_Pools.end())
            return nullptr;
        return static_cast<const SparseSet<T>*>(it->second.get());
    }

private:
    // Non-creating pool lookup (nullptr when the type was never added).
    // GetPool() above is the creating variant, used only by AddComponent.
    template<typename T>
    SparseSet<T>* FindPool()
    {
        auto it = m_Pools.find(std::type_index(typeid(T)));
        if (it == m_Pools.end())
            return nullptr;
        return static_cast<SparseSet<T>*>(it->second.get());
    }

    std::unordered_map<std::type_index, Scope<IPool>> m_Pools;

    std::vector<uint32_t> m_Generations; // indexed by entity index
    std::vector<uint32_t> m_FreeIndices; // recycled indices, LIFO
    uint32_t m_NextIndex = 0;
    uint32_t m_AliveCount = 0;
};

inline Entity Registry::CreateEntity()
{
    uint32_t index;
    if (!m_FreeIndices.empty())
    {
        // Recycle: the generation was already bumped in DestroyEntity, so
        // the new handle differs from every stale handle to this index.
        index = m_FreeIndices.back();
        m_FreeIndices.pop_back();
    }
    else
    {
        // Index 0xFFFFFF is reserved for the null entity — never hand it out.
        PM_CORE_ASSERT(m_NextIndex < Entity::kIndexMask,
                       "Entity index space exhausted (16.7M live entities)");
        index = m_NextIndex++;
        m_Generations.push_back(0);
    }
    ++m_AliveCount;
    return Entity{ (m_Generations[index] << Entity::kIndexBits) | index };
}

inline void Registry::DestroyEntity(Entity entity)
{
    PM_CORE_ASSERT(IsAlive(entity), "Destroying a dead or stale entity");
    // Remove the entity from EVERY pool first: a dangling component is a
    // dangling pointer's quieter cousin.
    for (auto& [type, pool] : m_Pools)
    {
        (void)type;
        if (pool->Contains(entity))
            pool->Remove(entity);
    }
    uint32_t index = entity.GetIndex();
    // Bump the generation: every stale handle to this index dies here.
    // 8 bits = 255 recycles; if it ever wraps, the assert retires the
    // index rather than letting two live entities share an identity.
    PM_CORE_ASSERT(m_Generations[index] < 0xFF,
                   "Entity generation wrapped — index retired, do not recycle");
    ++m_Generations[index];
    m_FreeIndices.push_back(index);
    --m_AliveCount;
}

inline bool Registry::IsAlive(Entity entity) const
{
    if (!entity.IsValid())
        return false;
    uint32_t index = entity.GetIndex();
    if (index >= m_Generations.size())
        return false;
    // The generation is the whole check: a stale handle carries the old one.
    return m_Generations[index] == entity.GetGeneration();
}

// A view is a query: "every entity with ALL of Ts...". It iterates the
// SMALLEST pool (the driver) and tests membership in the others, so a
// query for a rare component over a common one costs the rare count, not
// the common count. An entity destroyed mid-iteration is a logic error in
// the caller — views are snapshots of the pools at construction time only
// in the sense that the driver array is read live; do not add/remove
// components of the queried types while iterating a view.
//
// Defined after Registry (below) so the constructor can call GetPool()
// on the complete type — no forward declaration needed.
template<typename... Ts>
class View
{
public:
    explicit View(const Registry& registry)
    {
        const IPool* pools[] = { registry.GetPool<Ts>()... };
        m_Driver = nullptr;
        for (const IPool* pool : pools)
        {
            if (!pool)
            {
                // A component type nobody has: the view is EMPTY. Clear
                // everything and return — recording the null pool would
                // make SkipInvalid dereference it (a missing NON-first
                // type crashed the first draft; the harness only covered
                // the missing-first-type case). With m_Driver null,
                // begin() == end() and DriverSize() is 0.
                m_Driver = nullptr;
                m_Others.clear();
                return;
            }
            m_Others.push_back(pool);
            if (!m_Driver || pool->Size() < m_Driver->Size())
                m_Driver = pool;
        }
    }

    class Iterator
    {
    public:
        Iterator(const View* view, size_t index) : m_View(view), m_Index(index) { SkipInvalid(); }

        Entity operator*() const { return m_View->m_Driver->DenseEntities()[m_Index]; }

        Iterator& operator++()
        {
            ++m_Index;
            SkipInvalid();
            return *this;
        }

        bool operator!=(const Iterator& other) const { return m_Index != other.m_Index; }

    private:
        void SkipInvalid()
        {
            if (!m_View->m_Driver)
                return;
            const auto& dense = m_View->m_Driver->DenseEntities();
            while (m_Index < dense.size())
            {
                Entity entity = dense[m_Index];
                bool inAll = true;
                for (const IPool* pool : m_View->m_Others)
                {
                    if (!pool->Contains(entity))
                    {
                        inAll = false;
                        break;
                    }
                }
                if (inAll)
                    break;
                ++m_Index;
            }
        }

        const View* m_View;
        size_t m_Index;
    };

    Iterator begin() const { return Iterator(this, 0); }
    Iterator end() const { return Iterator(this, m_Driver ? m_Driver->Size() : 0); }

    // Number of entities in the DRIVER pool — an upper bound on the view,
    // not the view's own count (use std::distance for the exact count).
    size_t DriverSize() const { return m_Driver ? m_Driver->Size() : 0; }

private:
    const IPool* m_Driver = nullptr;
    std::vector<const IPool*> m_Others;
};

}
