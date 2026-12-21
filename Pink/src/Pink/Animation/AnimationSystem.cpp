#include "Pink/Animation/AnimationSystem.h"

#include "Pink/Animation/AnimationComponents.h"
#include "Pink/Core/Assert.h"

#include <cmath> // std::fmod

namespace Pink {

void AnimationSystem::OnInit()
{
    PM_CORE_ASSERT(m_Scene, "AnimationSystem: SetScene must be called before Run()");
}

void AnimationSystem::OnUpdate(float deltaTime)
{
    if (!m_Scene)
        return;

    View<AnimatorComponent> animators(m_Scene->GetRegistry());
    for (Entity entity : animators)
    {
        auto& animator = m_Scene->GetRegistry().GetComponent<AnimatorComponent>(entity);
        if (!animator.SkeletonAsset || !animator.Clip)
            continue; // nothing to pose yet; renderer falls back to bind pose

        const Skeleton& skeleton = *animator.SkeletonAsset;
        const AnimationClip& clip = *animator.Clip;
        PM_CORE_ASSERT(clip.GetTrackCount() == skeleton.GetJointCount(),
                       "Animator clip/skeleton joint-count mismatch");

        // --- Playback clock: looping/clamping policy lives HERE, not in
        // the clip. The clip only knows how to sample a time.
        if (animator.Playing)
        {
            animator.Time += deltaTime * animator.Speed;
            const float duration = clip.GetDuration();
            if (animator.Loop)
            {
                // fmod keeps the sign of the dividend; the +duration
                // correction makes reverse playback (Speed < 0) wrap to
                // the end instead of going negative forever.
                animator.Time = std::fmod(animator.Time, duration);
                if (animator.Time < 0.0f)
                    animator.Time += duration;
            }
            else if (animator.Time >= duration)
            {
                animator.Time = duration;
                animator.Playing = false; // one-shot finished; pose holds
            }
            else if (animator.Time < 0.0f)
            {
                animator.Time = 0.0f;
                animator.Playing = false;
            }
        }

        // --- Stage 1: sample the clip into a local pose.
        clip.Sample(skeleton, animator.Time, animator.LocalPose);

        // --- Stage 2: local -> model. One forward pass: joints are
        // stored parent-before-child (Skeleton's contract), so the
        // parent's model matrix is always already computed.
        const auto& joints = skeleton.GetJoints();
        animator.ModelPose.resize(joints.size());
        animator.SkinningMatrices.resize(joints.size());
        for (size_t i = 0; i < joints.size(); ++i)
        {
            const Mat4 local = animator.LocalPose[i].GetMatrix();
            animator.ModelPose[i] = joints[i].Parent >= 0
                ? animator.ModelPose[static_cast<size_t>(joints[i].Parent)] * local
                : local;

            // --- Stage 3: the skinning matrix. Read right-to-left:
            // InverseBindPose takes a bind-pose vertex into joint space,
            // ModelPose carries it back out with the joint where it is NOW.
            animator.SkinningMatrices[i] =
                animator.ModelPose[i] * joints[i].InverseBindPose;
        }
    }
}

}
