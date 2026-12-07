#pragma once

// AudioComponents.h — sound as ECS data (Lesson 19).
//
// The Lesson-16 rule holds: a component is PLAIN DATA. An entity with
// an AudioSourceComponent is an EMITTER — a sound that lives at the
// entity's world position (a humming machine, a waterfall, a torch).
// The AudioSystem reads these components every frame, starts
// PlayOnStart emitters, and keeps their voice positions glued to the
// entity's world matrix. One-shot sounds (impacts, clicks) do NOT use
// a component: they are events, not state, and go through
// AudioSystem::Play directly. Knowing which of the two a sound is —
// state or event — is most of audio architecture.

#include "Pink/Audio/AudioTypes.h"

#include <string>

namespace Pink {

struct AudioSourceComponent
{
    // Logical VFS path, e.g. "assets/audio/hum.wav" (Lesson 15).
    // Resolved and registered by the AudioSystem on first use.
    std::string Clip;

    float Volume = 1.0f;
    float Pitch  = 1.0f;
    bool  Loop   = false;
    bool  Spatial = true;
    // Start automatically the first frame the system sees this
    // component. Without it the component is just authored data the
    // editor can inspect (and a future script can trigger).
    bool  PlayOnStart = false;

    float MinDistance = 1.0f;
    float MaxDistance = 40.0f;
    AudioBus Bus = AudioBus::Sfx;
    int Priority = 0;
};

}
