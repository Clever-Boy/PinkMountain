#pragma once

// AudioSystem.h — positional audio as a Lesson-3 SubSystem (Lesson 19).
//
// WHY MINIAUDIO, AND WHY BEHIND A SEAM: writing a cross-platform audio
// backend from scratch means WASAPI on Windows, CoreAudio on macOS and
// ALSA/PulseAudio on Linux, plus WAV/FLAC/MP3 decoders and a resampler.
// That is a library's job, exactly like GLFW owns windowing (Lesson 6)
// and glad owns GL entry points (Lesson 7). miniaudio is a single C
// file (public domain / MIT-0), decodes WAV/FLAC/MP3, mixes, and does
// 3D spatialization. OpenAL would also work but is effectively
// unmaintained upstream (OpenAL Soft is the living fork); FMOD/Wwise
// are what shipped games use when they need an authoring tool, events
// and occlusion — at the price of licensing and a heavy SDK. The seam
// below (no miniaudio type in this header, PIMPL in the .cpp) is what
// keeps that future swap a one-file change.
//
// THE THREADING RULE THAT RUNS THE WHOLE DESIGN: the audio device
// pulls samples on its OWN thread, on a deadline measured in
// milliseconds. Miss it and you hear a click/glitch. So: never decode,
// allocate, lock or log on that thread (miniaudio's mixer handles it),
// and never block the game thread waiting for audio. Everything here
// is fire-and-forget from the main thread; finished voices are reaped
// in OnUpdate, not in an end-callback on the audio thread.
//
// FAILURE IS NOT FATAL: no speakers, a busy device, a headless CI box —
// OnInit logs the failure, IsReady() stays false, and every Play()
// becomes a no-op returning an invalid handle. A game must never crash
// because the player unplugged their headphones.

#include "Pink/Audio/AudioTypes.h"
#include "Pink/Core/Core.h"
#include "Pink/Core/SubSystem.h"
#include "Pink/Math/PinkMath.h"
#include "Pink/Scene/Entity.h"

#include <cstddef>
#include <string>

namespace Pink {

class Scene; // emitter sync reads AudioSourceComponents (optional)

class PINK_API AudioSystem : public SubSystem
{
public:
    // A fixed voice pool. 32 simultaneous sounds is generous for this
    // scene and typical for a small game (real engines cap voices for
    // CPU and for sanity — 200 overlapping impacts is mud, not
    // richness). Fixed size also means ma_sound objects never move:
    // miniaudio objects are address-sensitive and must not be copied
    // or relocated, so a std::vector<ma_sound> that reallocates would
    // corrupt every playing voice. The pool lives in one heap Impl.
    static constexpr size_t kMaxVoices = 32;

    AudioSystem();
    ~AudioSystem() override; // defined in the .cpp (Impl is incomplete here)

    AudioSystem(const AudioSystem&) = delete;
    AudioSystem& operator=(const AudioSystem&) = delete;

    // Priority 175: after Physics (150), before PostProcess (200).
    // Shutdown is reverse order, so audio dies before physics — no
    // contact callback can fire into a dead mixer during teardown.
    int GetInitPriority() const override { return 175; }

    // Optional: hand over the Scene so AudioSourceComponent emitters
    // are started and position-synced. Owned by the Sandbox, same
    // contract as PhysicsSystem::SetScene.
    void SetScene(Scene* scene) { m_Scene = scene; }

    bool IsReady() const { return m_Ready; }

    // Resolve a logical VFS path once and remember it. Deduplicated by
    // path; returns kInvalidAudioClip (and logs) if the file is not
    // mounted. Does not decode — decoding happens per voice, sharing
    // miniaudio's reference-counted file data.
    AudioClipId RegisterClip(const std::string& logicalPath);

    // Start a voice. Returns an invalid handle if audio is not ready,
    // the clip is invalid, or every voice is busy with higher-priority
    // work. Stealing policy: free slot first, then a finished voice,
    // then lowest priority / oldest — never a Priority >= 100 voice
    // (music is unstealable).
    VoiceHandle Play(AudioClipId clip, const AudioPlayParams& params = {});
    VoiceHandle PlayOneShot(const std::string& logicalPath,
                            const AudioPlayParams& params = {})
    {
        return Play(RegisterClip(logicalPath), params);
    }

    // All handle operations validate the generation first: a stale
    // handle (voice finished and slot recycled) is a safe no-op.
    void Stop(VoiceHandle voice);
    bool IsPlaying(VoiceHandle voice) const;
    void SetVoicePosition(VoiceHandle voice, Vec3 position);
    void SetVoiceVelocity(VoiceHandle voice, Vec3 velocity);
    void SetVoiceVolume(VoiceHandle voice, float volume); // base gain, bus applied on top
    void SetVoicePitch(VoiceHandle voice, float pitch);

    // The listener is the player's ears: normally the camera. Forward
    // is where the camera looks (not where it moves); up is world +Y.
    // Call every frame after the camera moves — one frame of lag is
    // inaudible, a stale listener is not (sounds pan to the wrong side).
    void SetListener(Vec3 position, Vec3 forward, Vec3 up = Vec3{ 0.0f, 1.0f, 0.0f });

    void  SetMasterVolume(float volume);
    float GetMasterVolume() const { return m_MasterVolume; }
    void  SetBusVolume(AudioBus bus, float volume);
    float GetBusVolume(AudioBus bus) const;
    void  SetMuted(bool muted);
    bool  IsMuted() const { return m_Muted; }

    size_t GetActiveVoiceCount() const;

protected:
    void OnInit() override;
    void OnUpdate(float deltaTime) override;
    void OnShutdown() override;

private:
    struct Impl; // ma_engine + voice pool + clip registry (AudioSystem.cpp)
    Scope<Impl> m_Impl;

    Scene* m_Scene = nullptr;
    bool   m_Ready = false;
    float  m_MasterVolume = 0.9f;
    float  m_BusVolumes[static_cast<size_t>(AudioBus::Count)] = { 0.7f, 1.0f, 1.0f };
    bool   m_Muted = false;
};

}
