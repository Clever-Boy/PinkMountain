// AudioSystem.cpp — the miniaudio backend (Lesson 19).
//
// This is the ONLY translation unit in the engine that includes
// <miniaudio.h>, mirroring the glad rule (Lesson 7: glad/gl.h lives
// only in Renderer/OpenGL/*.cpp). Everything above this file speaks
// AudioTypes.h. If we ever swap in OpenAL Soft or FMOD, this file is
// rewritten and nothing else changes.

#include "Pink/Audio/AudioSystem.h"

#include "Pink/Audio/AudioComponents.h"
#include "Pink/Core/Log.h"
#include "Pink/Core/VirtualFileSystem.h"
#include "Pink/Physics/PhysicsComponents.h"
#include "Pink/Scene/Components.h"
#include "Pink/Scene/Scene.h"

#include <miniaudio.h> // declarations only; miniaudio.c is its own target

#include <algorithm> // std::clamp
#include <array>
#include <cmath>
#include <unordered_map>
#include <vector>

namespace Pink {

struct AudioSystem::Impl
{
    // One pooled voice. The ma_sound is initialized in place, used in
    // place, and uninitialized in place — its ADDRESS never changes
    // for the life of the Impl (miniaudio objects are not movable).
    struct Voice
    {
        ma_sound Sound{};
        bool     Initialized = false; // ma_sound_init_* has run
        bool     Active      = false; // slot is claimed by a Play()
        uint32_t Generation  = 1;     // bumped on free; kills stale handles
        AudioBus Bus         = AudioBus::Sfx;
        float    BaseVolume  = 1.0f;  // authored gain; bus gain multiplies it
        int      Priority    = 0;
        bool     Loop        = false;
        uint64_t StartSequence = 0;   // age ordering for voice stealing
    };

    struct Clip
    {
        std::string LogicalPath;
        std::string PhysicalPath; // VFS-resolved, handed to miniaudio
    };

    ma_engine Engine{};
    bool      EngineInitialized = false;

    std::array<Voice, kMaxVoices> Voices{};
    std::vector<Clip>             Clips;
    std::unordered_map<std::string, AudioClipId> ClipByPath;
    // PlayOnStart emitters: entity id -> its looping voice.
    std::unordered_map<uint32_t, VoiceHandle> EmitterVoices;
    uint64_t NextSequence = 1;

    // Validate a handle against the pool. Returns nullptr for stale or
    // invalid handles — every public operation treats that as a no-op.
    // (A method of Impl, not a free function: Impl is a private nested
    // type, so only AudioSystem members and Impl itself may name it.)
    Voice* Resolve(VoiceHandle handle)
    {
        if (!handle.IsValid() || handle.Index >= Voices.size())
            return nullptr;
        Voice& voice = Voices[handle.Index];
        if (!voice.Active || !voice.Initialized ||
            voice.Generation != handle.Generation)
            return nullptr;
        return &voice;
    }
};

namespace {

float ClampVolume(float volume)
{
    // Linear gain. Allow a little headroom above 1 for quiet sources,
    // but cap it: summed voices clip at the device, and clipping is
    // distortion, not loudness. (A limiter would be the grown-up fix.)
    return std::clamp(volume, 0.0f, 1.5f);
}

Vec3 WorldPositionOf(const TransformComponent& transform)
{
    // Column-major Mat4: the translation column is m[12..14] (Lesson 5).
    const Mat4& w = transform.WorldMatrix;
    return Vec3{ w.m[12], w.m[13], w.m[14] };
}

} // namespace

AudioSystem::AudioSystem()
    : m_Impl(CreateScope<Impl>())
{
}

AudioSystem::~AudioSystem() = default;

void AudioSystem::OnInit()
{
    if (m_Ready)
        return;

    ma_engine_config config = ma_engine_config_init();
    config.listenerCount = 1; // one player, one pair of ears

    ma_result result = ma_engine_init(&config, &m_Impl->Engine);
    if (result != MA_SUCCESS)
    {
        // Not fatal (see header): log, stay unready, Play() no-ops.
        // A missing audio device must never take the game down.
        PM_CORE_ERROR("AudioSystem: ma_engine_init failed (result {}), audio disabled",
                      static_cast<int>(result));
        m_Ready = false;
        return;
    }

    m_Impl->EngineInitialized = true;
    m_Ready = true;
    ma_engine_set_volume(&m_Impl->Engine, m_Muted ? 0.0f : m_MasterVolume);
    SetListener(Vec3{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, -1.0f });
    PM_CORE_INFO("AudioSystem initialized (miniaudio, {} voices)", kMaxVoices);
}

void AudioSystem::OnShutdown()
{
    if (!m_Impl->EngineInitialized)
    {
        m_Ready = false;
        return;
    }

    // Voices first, engine last: a ma_sound must be uninitialized
    // before the engine that owns its node graph goes away.
    for (auto& voice : m_Impl->Voices)
    {
        if (voice.Initialized)
        {
            ma_sound_stop(&voice.Sound);
            ma_sound_uninit(&voice.Sound);
            voice.Initialized = false;
        }
        voice.Active = false;
        ++voice.Generation;
    }
    m_Impl->EmitterVoices.clear();

    ma_engine_uninit(&m_Impl->Engine);
    m_Impl->EngineInitialized = false;
    m_Ready = false;
    PM_CORE_INFO("AudioSystem shut down");
}

AudioClipId AudioSystem::RegisterClip(const std::string& logicalPath)
{
    auto it = m_Impl->ClipByPath.find(logicalPath);
    if (it != m_Impl->ClipByPath.end())
        return it->second;

    auto physical = VirtualFileSystem::Resolve(logicalPath);
    if (!physical)
    {
        PM_CORE_ERROR("AudioSystem: clip not found through VFS: {}", logicalPath);
        return kInvalidAudioClip;
    }

    AudioClipId id = static_cast<AudioClipId>(m_Impl->Clips.size());
    m_Impl->Clips.push_back(Impl::Clip{ logicalPath, physical->string() });
    m_Impl->ClipByPath.emplace(logicalPath, id);
    return id;
}

VoiceHandle AudioSystem::Play(AudioClipId clip, const AudioPlayParams& params)
{
    if (!m_Ready || clip == kInvalidAudioClip || clip >= m_Impl->Clips.size())
        return VoiceHandle{};

    // --- Pick a voice ---------------------------------------------------
    // 1. A free slot. 2. A finished non-looping voice (reap inline so a
    // burst of impacts does not wait for OnUpdate). 3. Steal the
    // lowest-priority, oldest voice — but never Priority >= 100.
    Impl::Voice* chosen = nullptr;
    size_t chosenIndex = 0;

    for (size_t i = 0; i < m_Impl->Voices.size() && !chosen; ++i)
    {
        if (!m_Impl->Voices[i].Active)
        {
            chosen = &m_Impl->Voices[i];
            chosenIndex = i;
        }
    }
    for (size_t i = 0; i < m_Impl->Voices.size() && !chosen; ++i)
    {
        auto& voice = m_Impl->Voices[i];
        if (voice.Active && voice.Initialized && !voice.Loop &&
            ma_sound_at_end(&voice.Sound))
        {
            chosen = &voice;
            chosenIndex = i;
        }
    }
    if (!chosen) // only steal when nothing free or finished exists
    {
        for (size_t i = 0; i < m_Impl->Voices.size(); ++i)
        {
            auto& voice = m_Impl->Voices[i];
            if (!voice.Active || voice.Priority >= 100)
                continue;
            if (!chosen || voice.Priority < chosen->Priority ||
                (voice.Priority == chosen->Priority &&
                 voice.StartSequence < chosen->StartSequence))
            {
                chosen = &voice;
                chosenIndex = i;
            }
        }
    }
    if (!chosen)
    {
        PM_CORE_WARN("AudioSystem: all {} voices busy with protected work, sound dropped",
                     kMaxVoices);
        return VoiceHandle{};
    }

    // Recycled slot: tear the old sound down and bump the generation
    // so any handle to the previous occupant is now stale.
    if (chosen->Initialized)
    {
        ma_sound_stop(&chosen->Sound);
        ma_sound_uninit(&chosen->Sound);
        chosen->Initialized = false;
        ++chosen->Generation;
    }

    // --- Initialize the new sound ---------------------------------------
    ma_uint32 flags = 0;
    if (params.Stream)
        flags |= MA_SOUND_FLAG_STREAM;   // music: read from disk as it plays
    else
        flags |= MA_SOUND_FLAG_DECODE;   // SFX: decode now, not on the audio thread
    if (!params.Spatial)
        flags |= MA_SOUND_FLAG_NO_SPATIALIZATION;

    const std::string& path = m_Impl->Clips[clip].PhysicalPath;
    ma_result result = ma_sound_init_from_file(
        &m_Impl->Engine, path.c_str(), flags, nullptr, nullptr, &chosen->Sound);
    if (result != MA_SUCCESS)
    {
        PM_CORE_ERROR("AudioSystem: failed to load '{}' (result {})",
                      path, static_cast<int>(result));
        chosen->Active = false;
        return VoiceHandle{};
    }
    chosen->Initialized = true;
    chosen->Active = true;
    chosen->Bus = params.Bus;
    chosen->BaseVolume = ClampVolume(params.Volume);
    chosen->Priority = params.Priority;
    chosen->Loop = params.Loop;
    chosen->StartSequence = m_Impl->NextSequence++;

    ma_sound_set_looping(&chosen->Sound, params.Loop ? MA_TRUE : MA_FALSE);
    ma_sound_set_volume(&chosen->Sound,
                        chosen->BaseVolume * GetBusVolume(params.Bus));
    ma_sound_set_pitch(&chosen->Sound, std::max(params.Pitch, 0.01f));

    if (params.Spatial)
    {
        ma_sound_set_position(&chosen->Sound,
                              params.Position.x, params.Position.y, params.Position.z);
        ma_sound_set_velocity(&chosen->Sound,
                              params.Velocity.x, params.Velocity.y, params.Velocity.z);
        ma_sound_set_attenuation_model(&chosen->Sound, ma_attenuation_model_inverse);
        float minDistance = std::max(params.MinDistance, 0.01f);
        float maxDistance = std::max(params.MaxDistance, minDistance + 0.01f);
        ma_sound_set_min_distance(&chosen->Sound, minDistance);
        ma_sound_set_max_distance(&chosen->Sound, maxDistance);
        ma_sound_set_rolloff(&chosen->Sound, std::max(params.Rolloff, 0.0f));
        ma_sound_set_doppler_factor(&chosen->Sound, 1.0f);
    }

    result = ma_sound_start(&chosen->Sound);
    if (result != MA_SUCCESS)
    {
        PM_CORE_ERROR("AudioSystem: ma_sound_start failed (result {})",
                      static_cast<int>(result));
        ma_sound_uninit(&chosen->Sound);
        chosen->Initialized = false;
        chosen->Active = false;
        ++chosen->Generation;
        return VoiceHandle{};
    }

    return VoiceHandle{ static_cast<uint32_t>(chosenIndex), chosen->Generation };
}

void AudioSystem::Stop(VoiceHandle handle)
{
    if (!m_Ready)
        return;
    Impl::Voice* voice = m_Impl->Resolve(handle);
    if (!voice)
        return;
    ma_sound_stop(&voice->Sound);
    ma_sound_uninit(&voice->Sound);
    voice->Initialized = false;
    voice->Active = false;
    ++voice->Generation; // the handle the caller holds is now stale
}

bool AudioSystem::IsPlaying(VoiceHandle handle) const
{
    if (!m_Ready)
        return false;
    Impl::Voice* voice = m_Impl->Resolve(handle);
    return voice && ma_sound_is_playing(&voice->Sound);
}

void AudioSystem::SetVoicePosition(VoiceHandle handle, Vec3 position)
{
    if (Impl::Voice* voice = m_Ready ? m_Impl->Resolve(handle) : nullptr)
        ma_sound_set_position(&voice->Sound, position.x, position.y, position.z);
}

void AudioSystem::SetVoiceVelocity(VoiceHandle handle, Vec3 velocity)
{
    if (Impl::Voice* voice = m_Ready ? m_Impl->Resolve(handle) : nullptr)
        ma_sound_set_velocity(&voice->Sound, velocity.x, velocity.y, velocity.z);
}

void AudioSystem::SetVoiceVolume(VoiceHandle handle, float volume)
{
    if (Impl::Voice* voice = m_Ready ? m_Impl->Resolve(handle) : nullptr)
    {
        voice->BaseVolume = ClampVolume(volume);
        ma_sound_set_volume(&voice->Sound,
                            voice->BaseVolume * GetBusVolume(voice->Bus));
    }
}

void AudioSystem::SetVoicePitch(VoiceHandle handle, float pitch)
{
    if (Impl::Voice* voice = m_Ready ? m_Impl->Resolve(handle) : nullptr)
        ma_sound_set_pitch(&voice->Sound, std::max(pitch, 0.01f));
}

void AudioSystem::SetListener(Vec3 position, Vec3 forward, Vec3 up)
{
    if (!m_Ready)
        return;
    ma_engine_listener_set_position(&m_Impl->Engine, 0,
                                    position.x, position.y, position.z);
    // A zero forward would make panning undefined; keep the last good
    // direction instead of feeding the mixer a degenerate basis.
    if (LengthSq(forward) > 1e-8f)
    {
        Vec3 f = Normalize(forward);
        ma_engine_listener_set_direction(&m_Impl->Engine, 0, f.x, f.y, f.z);
    }
    if (LengthSq(up) > 1e-8f)
    {
        Vec3 u = Normalize(up);
        ma_engine_listener_set_world_up(&m_Impl->Engine, 0, u.x, u.y, u.z);
    }
}

void AudioSystem::SetMasterVolume(float volume)
{
    m_MasterVolume = ClampVolume(volume);
    if (m_Ready)
        ma_engine_set_volume(&m_Impl->Engine, m_Muted ? 0.0f : m_MasterVolume);
}

void AudioSystem::SetBusVolume(AudioBus bus, float volume)
{
    if (bus >= AudioBus::Count)
        return;
    m_BusVolumes[static_cast<size_t>(bus)] = ClampVolume(volume);
    if (!m_Ready)
        return;
    // Bus gain is applied per voice (base * bus). With volume-only
    // buses this is mathematically the mixing-graph gain stage; the
    // day a bus needs effects, it becomes a ma_sound_group and this
    // loop is replaced by one group-volume call.
    for (auto& voice : m_Impl->Voices)
    {
        if (voice.Active && voice.Initialized && voice.Bus == bus)
            ma_sound_set_volume(&voice.Sound,
                                voice.BaseVolume * m_BusVolumes[static_cast<size_t>(bus)]);
    }
}

float AudioSystem::GetBusVolume(AudioBus bus) const
{
    if (bus >= AudioBus::Count)
        return 1.0f;
    return m_BusVolumes[static_cast<size_t>(bus)];
}

void AudioSystem::SetMuted(bool muted)
{
    m_Muted = muted;
    if (m_Ready)
        ma_engine_set_volume(&m_Impl->Engine, m_Muted ? 0.0f : m_MasterVolume);
}

size_t AudioSystem::GetActiveVoiceCount() const
{
    size_t count = 0;
    for (const auto& voice : m_Impl->Voices)
        if (voice.Active)
            ++count;
    return count;
}

void AudioSystem::OnUpdate(float /*deltaTime*/)
{
    if (!m_Ready)
        return;

    // Reap finished one-shots on the MAIN thread. miniaudio offers an
    // end callback, but it fires on the audio thread where uninit is
    // forbidden — polling at frame rate is the correct, boring answer.
    for (auto& voice : m_Impl->Voices)
    {
        if (voice.Active && voice.Initialized && !voice.Loop &&
            ma_sound_at_end(&voice.Sound))
        {
            ma_sound_uninit(&voice.Sound);
            voice.Initialized = false;
            voice.Active = false;
            ++voice.Generation;
        }
    }

    // --- ECS emitters -----------------------------------------------------
    // NOTE the one-frame lag: subsystems update BEFORE the client's
    // OnUpdate calls Scene::Update, so WorldMatrix here is last
    // frame's. For audio that is inaudible; for rendering it would not
    // be. (Ordering is a design decision, not an accident — Lesson 3.)
    if (!m_Scene)
        return;

    auto& registry = m_Scene->GetRegistry();
    View<AudioSourceComponent, TransformComponent> emitters(registry);
    for (Entity entity : emitters)
    {
        const auto& source = registry.GetComponent<AudioSourceComponent>(entity);
        const auto& transform = registry.GetComponent<TransformComponent>(entity);

        auto it = m_Impl->EmitterVoices.find(entity.GetId());
        VoiceHandle handle = (it != m_Impl->EmitterVoices.end())
                                 ? it->second
                                 : VoiceHandle{};
        bool hasVoice = handle.IsValid() && IsPlaying(handle);

        if (!hasVoice && source.PlayOnStart && !source.Clip.empty())
        {
            AudioPlayParams params;
            params.Volume = source.Volume;
            params.Pitch = source.Pitch;
            params.Loop = source.Loop;
            params.Spatial = source.Spatial;
            params.Position = WorldPositionOf(transform);
            params.MinDistance = source.MinDistance;
            params.MaxDistance = source.MaxDistance;
            params.Bus = source.Bus;
            params.Priority = source.Priority;
            handle = Play(RegisterClip(source.Clip), params);
            if (handle.IsValid())
            {
                m_Impl->EmitterVoices[entity.GetId()] = handle;
                hasVoice = true;
            }
        }

        if (hasVoice)
        {
            // Glue the voice to the entity. Velocity comes from the
            // rigidbody when there is one (doppler); volume/pitch are
            // re-read from the component so Inspector sliders are live.
            SetVoicePosition(handle, WorldPositionOf(transform));
            if (registry.HasComponent<RigidbodyComponent>(entity))
                SetVoiceVelocity(handle,
                                 registry.GetComponent<RigidbodyComponent>(entity).Velocity);
            SetVoiceVolume(handle, source.Volume);
            SetVoicePitch(handle, source.Pitch);
        }
        else if (it != m_Impl->EmitterVoices.end() && !source.PlayOnStart)
        {
            m_Impl->EmitterVoices.erase(it);
        }
    }
}

}
