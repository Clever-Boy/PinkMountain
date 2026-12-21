#pragma once

// AnimationSystem.h — sample -> local pose -> model pose -> palette.
//
// Priority 195: after Physics (150), Audio (175), and Scripting (190) —
// a script that sets clip/time/speed in its OnUpdate sees the result THIS
// frame — and before PostProcess (200). Subsystem OnUpdate runs before
// the client's OnUpdate (Application::Run), so the palette is final
// before Scene::Update propagates entity world matrices and long before
// OnRender uploads it. Animation is a visual system: it steps on the
// VARIABLE frame dt, not the fixed physics tick. (Gameplay-critical
// animation — root motion feeding a character controller — is the
// exception real engines make; noted, not built today.)

#include "Pink/Core/SubSystem.h"
#include "Pink/Scene/Scene.h"

namespace Pink {

class PINK_API AnimationSystem : public SubSystem
{
public:
    void SetScene(Scene* scene) { m_Scene = scene; }

    void OnInit() override;
    void OnUpdate(float deltaTime) override;

    int GetInitPriority() const override { return 195; }

private:
    Scene* m_Scene = nullptr; // owned by the Sandbox (Lesson 16 pattern)
};

}
