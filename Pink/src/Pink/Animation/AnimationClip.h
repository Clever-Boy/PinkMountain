#pragma once

// AnimationClip.h — keyframe tracks + sampling (Lesson 21).
//
// A clip is DATA, not behaviour: for each joint, three independent tracks
// (position / rotation / scale), each a time-sorted list of keys. Sampling
// a clip at time t produces one LOCAL Transform per joint — the "local
// pose". Turning locals into model-space matrices and then into a skinning
// palette is the AnimationSystem's job, deliberately separate: sampling,
// blending, IK, and local-to-model are distinct stages in every real
// animation runtime (ozz-animation names them SamplingJob, BlendingJob,
// IK jobs, LocalToModelJob), and keeping the seams is what lets each stage
// be tested and replaced independently.
//
// CHANNELS ARE INDEPENDENT because animators key them independently: a
// joint may have rotation keys and no position keys. A missing channel
// falls back to the joint's BIND local value — never to zero/identity,
// which would collapse the joint to its parent's origin.
//
// INTERPOLATION CHOICES:
//   position/scale : linear (lerp). Constant velocity between keys.
//   rotation       : quaternion slerp (Lesson 5). Constant ANGULAR
//                    velocity, shortest arc. Euler-angle lerp is the
//                    classic beginner bug: it speeds up, slows down, and
//                    can take the long way around.
// Keys are assumed sorted by time (importers guarantee this; our builder
// asserts it). Sampling binary-searches with std::upper_bound; a
// production runtime caches the last key index per track because playback
// is frame-coherent — that cache is a build-task stretch, not a need yet.

#include "Pink/Animation/Skeleton.h"
#include "Pink/Core/Assert.h"
#include "Pink/Core/Core.h"
#include "Pink/Math/PinkMath.h"

#include <string>
#include <vector>

namespace Pink {

struct Vec3Key { float Time = 0.0f; Vec3 Value; };
struct QuatKey { float Time = 0.0f; Quat Value = Quat::Identity(); };

struct JointTrack
{
    std::vector<Vec3Key> Positions;
    std::vector<QuatKey> Rotations;
    std::vector<Vec3Key> Scales;
};

class PINK_API AnimationClip
{
public:
    AnimationClip(std::string name, float durationSeconds, uint32_t jointCount)
        : m_Name(std::move(name)), m_Duration(durationSeconds), m_Tracks(jointCount)
    {
        PM_CORE_ASSERT(m_Duration > 0.0f, "AnimationClip duration must be positive");
    }

    const std::string& GetName() const { return m_Name; }
    float GetDuration() const { return m_Duration; }
    uint32_t GetTrackCount() const { return static_cast<uint32_t>(m_Tracks.size()); }

    JointTrack& GetTrack(uint32_t joint)
    {
        PM_CORE_ASSERT(joint < m_Tracks.size(), "AnimationClip track index out of range");
        return m_Tracks[joint];
    }

    // Fills outLocalPose with one local Transform per skeleton joint.
    // `time` is expected inside [0, duration]; the caller (AnimationSystem)
    // owns looping/clamping policy, this function only samples.
    void Sample(const Skeleton& skeleton, float time,
                std::vector<Transform>& outLocalPose) const;

private:
    std::string m_Name;
    float m_Duration = 0.0f;
    std::vector<JointTrack> m_Tracks; // indexed by joint, same order as Skeleton
};

}
