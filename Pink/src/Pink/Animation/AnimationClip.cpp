#include "Pink/Animation/AnimationClip.h"

#include <algorithm> // std::upper_bound, std::clamp

namespace Pink {

namespace {

void AssertSorted(const std::vector<Vec3Key>& keys)
{
    for (size_t i = 1; i < keys.size(); ++i)
        PM_CORE_ASSERT(keys[i].Time >= keys[i - 1].Time,
                       "Animation keys must be sorted by time");
}

void AssertSorted(const std::vector<QuatKey>& keys)
{
    for (size_t i = 1; i < keys.size(); ++i)
        PM_CORE_ASSERT(keys[i].Time >= keys[i - 1].Time,
                       "Animation keys must be sorted by time");
}

// Finds the segment [k0, k1] containing `time` and the blend factor in it.
// Before the first key / after the last key: clamp to that key (factor 0).
// Looping is NOT handled here — wrapping time is playback policy.
template<typename Key>
struct Segment { const Key* A; const Key* B; float T; };

template<typename Key>
Segment<Key> FindSegment(const std::vector<Key>& keys, float time)
{
    PM_CORE_ASSERT(!keys.empty(), "FindSegment on an empty track");
    if (time <= keys.front().Time || keys.size() == 1)
        return { &keys.front(), &keys.front(), 0.0f };
    if (time >= keys.back().Time)
        return { &keys.back(), &keys.back(), 0.0f };

    // First key STRICTLY after `time`; the segment is [it-1, it].
    auto it = std::upper_bound(keys.begin(), keys.end(), time,
        [](float value, const Key& key) { return value < key.Time; });
    const Key& b = *it;
    const Key& a = *(it - 1);
    float span = b.Time - a.Time;
    // Duplicate timestamps (span 0) are legal in imported data (a hard cut);
    // guard the division and snap to the later key.
    float t = span > 0.0f ? std::clamp((time - a.Time) / span, 0.0f, 1.0f) : 1.0f;
    return { &a, &b, t };
}

Vec3 SampleVec3(const std::vector<Vec3Key>& keys, float time, const Vec3& fallback)
{
    if (keys.empty())
        return fallback; // unkeyed channel = bind value, never zero
    Segment<Vec3Key> s = FindSegment(keys, time);
    return s.A->Value + (s.B->Value - s.A->Value) * s.T; // lerp
}

Quat SampleQuat(const std::vector<QuatKey>& keys, float time, const Quat& fallback)
{
    if (keys.empty())
        return fallback;
    Segment<QuatKey> s = FindSegment(keys, time);
    // Slerp (Lesson 5) already handles the q / -q shortest-arc flip and the
    // near-identical-keys fallback. Normalize defensively: imported keys
    // are not always perfectly unit length, and a non-unit quat shears.
    return Slerp(s.A->Value.Normalized(), s.B->Value.Normalized(), s.T);
}

} // namespace

void AnimationClip::Sample(const Skeleton& skeleton, float time,
                           std::vector<Transform>& outLocalPose) const
{
    PM_CORE_ASSERT(m_Tracks.size() == skeleton.GetJointCount(),
                   "Clip track count must match the skeleton joint count");
    outLocalPose.resize(skeleton.GetJointCount());

    const auto& joints = skeleton.GetJoints();
    for (size_t i = 0; i < joints.size(); ++i)
    {
        const JointTrack& track = m_Tracks[i];
        AssertSorted(track.Positions);
        AssertSorted(track.Rotations);
        AssertSorted(track.Scales);

        Transform& local = outLocalPose[i];
        local.Position = SampleVec3(track.Positions, time, joints[i].BindLocal.Position);
        local.Rotation = SampleQuat(track.Rotations, time, joints[i].BindLocal.Rotation);
        local.Scale    = SampleVec3(track.Scales,    time, joints[i].BindLocal.Scale);
    }
}

}
