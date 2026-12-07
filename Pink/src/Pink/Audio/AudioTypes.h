#pragma once

// AudioTypes.h — the vocabulary of the audio system (Lesson 19).
//
// This header is deliberately free of miniaudio types, exactly like
// RendererAPI.h is free of OpenGL types (Lesson 7). Gameplay code, ECS
// components and the editor all speak in THESE types; only
// AudioSystem.cpp includes <miniaudio.h>. That seam is what lets us
// swap miniaudio for OpenAL, FMOD or Wwise later without touching a
// single call site — and it keeps a 4 MB C header out of every
// translation unit that merely wants to play a click.

#include "Pink/Math/PinkMath.h"

#include <cstdint>

namespace Pink {

// A bus is a gain stage a whole category of sounds flows through.
// The player's options screen has exactly these sliders: Music, SFX, UI.
// Master volume lives on the engine itself (AudioSystem::SetMasterVolume).
// Today a bus is "just" a multiplier applied to every voice on it; the
// day we add reverb sends or sidechain ducking, the bus becomes a node
// in a mixing graph — but the call sites will not change, because they
// already name the bus instead of baking a final volume.
enum class AudioBus : uint8_t
{
    Music = 0,
    Sfx   = 1,
    Ui    = 2,
    Count = 3
};

// A registered clip: a logical VFS path resolved once (Lesson 15).
// Registering is cheap and does NOT decode — miniaudio's resource
// manager reference-counts the file data, so ten voices playing the
// same impact share one copy in memory. The id is stable for the
// lifetime of the AudioSystem.
using AudioClipId = uint32_t;
inline constexpr AudioClipId kInvalidAudioClip = 0xFFFFFFFFu;

// A playing (or finished) voice. Same generational-handle trick as
// Entity (Lesson 16): voices are pooled and recycled, so a bare index
// would let a stale handle stop somebody else's sound. The generation
// is bumped every time the slot is freed; a stale handle simply fails
// validation and every operation on it is a safe no-op.
struct VoiceHandle
{
    uint32_t Index      = 0xFFFFFFFFu;
    uint32_t Generation = 0;

    bool IsValid() const { return Index != 0xFFFFFFFFu; }
    bool operator==(const VoiceHandle& other) const
    {
        return Index == other.Index && Generation == other.Generation;
    }
    bool operator!=(const VoiceHandle& other) const { return !(*this == other); }
};

// Everything Play() needs, with defaults tuned for a short positional
// one-shot (the common case). Named fields beat a 10-argument function:
//   AudioPlayParams p; p.Position = hit.Point; p.Volume = 0.8f;
//   audio->Play(impactClip, p);
struct AudioPlayParams
{
    float Volume = 1.0f;  // linear gain, 1 = as authored, >1 amplifies
    float Pitch  = 1.0f;  // playback rate multiplier; must be > 0
    bool  Loop   = false;
    // Spatial sounds are panned/attenuated relative to the listener and
    // should be MONO sources (a stereo file already has a left/right
    // baked in — spatializing it fights the recording). Music and UI
    // set Spatial = false.
    bool  Spatial = true;
    // Stream long files (music) from disk instead of decoding them
    // whole into memory. Short SFX decode up front: the decode cost is
    // paid at load, never on the audio thread mid-explosion.
    bool  Stream = false;

    Vec3 Position{ 0.0f, 0.0f, 0.0f }; // world space (spatial only)
    Vec3 Velocity{ 0.0f, 0.0f, 0.0f }; // m/s, feeds the doppler shift

    // Inverse-distance attenuation (the OpenAL model): full volume
    // inside MinDistance, then gain falls as MinDistance / distance,
    // clamped so it never drops below the MaxDistance floor. These are
    // in WORLD units — our cubes are 1 m, the camera sits ~8 m out.
    float MinDistance = 1.0f;
    float MaxDistance = 40.0f;
    float Rolloff     = 1.0f; // >1 = falls off faster than physical

    AudioBus Bus = AudioBus::Sfx;
    // Voice-stealing priority: when all 32 voices are busy, the
    // lowest-priority (then oldest) voice is stolen. Music uses 100
    // so a burst of impacts can never kill the soundtrack.
    int Priority = 0;
};

}
