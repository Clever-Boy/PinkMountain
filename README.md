# PinkMountain Engine

A modern 3D game engine in **C++20**, built lesson-by-lesson as a learning project.
Every system is written from scratch and commented with the *why* behind each design
decision — the goal is understanding, not just a working renderer.

> Status: Lessons 1–22 complete. The engine opens a window, compiles GLSL shaders
> with hot-reload, and renders three lit cubes on a shadowed floor in HDR —
> with bloom, exposure, and filmic tone mapping — through an API-agnostic
> renderer seam (OpenGL backend): cameras (Lesson 11), forward lighting with
> Blinn-Phong and PBR Cook-Torrance (Lesson 12), shadow mapping (Lesson 13),
> post-processing (Lesson 14), an asset pipeline — virtual file system,
> asset handles, async loading, hot reload, and real OBJ mesh loading
> (Lesson 15) — a scene graph built on a sparse-set ECS with generational
> entity handles and a transform hierarchy (Lesson 16) — a Dear
> ImGui editor: dockspace, scene viewport, entity hierarchy, live inspector,
> and post-process controls (Lesson 17) — physics: fixed-step
> semi-implicit Euler integration, AABB/sphere collision, impulse +
> Baumgarte positional correction, friction and restitution (Lesson 18)
> — and now audio: a miniaudio backend behind a seam, a 32-voice pool
> with priority stealing, Music/SFX/UI buses, positional emitters, and
> physics impacts that thud at their contact point (Lesson 19) —
> and now scripting: an embedded Lua 5.4 VM with per-entity script
> instances, a checked `pink.*` binding API, queued physics-contact
> delivery, and hot reload (Lesson 20) — and animation: a joint
> skeleton with bind pose + inverse bind matrices, keyframe clips
> sampled with quaternion slerp, and linear-blend GPU skinning
> (Lesson 21) — and particles: CPU-simulated fixed pools (spawn /
> integrate / swap-remove) drawn as instanced camera-facing billboards,
> additive HDR sparks that bloom and sorted alpha smoke (Lesson 22).
> The cubes fall, bounce, and settle; Space pops the gold cube, R resets,
> M mutes. The gold cube also hops on its own — that behaviour is a
> Lua file, not C++.

## What's inside (by lesson)

| Lesson | System | Key files |
|--------|--------|-----------|
| 1 | Project setup, logging, asserts |  `Pink/Core/Log.h`, `Core/Assert.h`, CMake + FetchContent |
| 2 | Main loop, fixed timestep (1/60 accumulator), FPS tracking |  `Pink/Core/Application.h`, `Core/Timer.h`, `Core/EntryPoint.h` |
| 3 | Subsystems + type-indexed service locator |  `Pink/Core/SubSystem.h`, `Core/ServiceLocator.h` |
| 4 | Memory: linear / stack / pool allocators |  `Pink/Memory/Allocator.h`, `Memory/MemoryService.h` |
| 5 | Math: Vec/Mat/Quat from scratch (OpenGL conventions) |  `Pink/src/Pink/Math/PinkMath.h` (header-only) |
| 6 | Platform: GLFW window, input polling, resize callbacks |  `Pink/Platform/Window.h`, `Platform/Input.h`, `Platform/GLFW/` |
| 7 | Renderer abstraction + OpenGL backend (vendored glad loader) | `Pink/Renderer/RendererAPI.h`, `Renderer/Renderer.h`, `Renderer/OpenGL/`, `Pink/vendor/glad/` |
| 8 | Shaders: GLSL compile/link, uniforms, hot-reload | `Pink/Renderer/Shader.h`, `Renderer/OpenGL/OpenGLShader.*`, `Sandbox/assets/shaders/` |
| 9 | Buffers & meshes: VBO/VAO/EBO, vertex layouts, first triangle | `Pink/Renderer/Buffer.h`, `Renderer/VertexArray.h`, `Renderer/OpenGL/OpenGL*.cpp`, `Renderer::Submit` |
| 10 | Textures: stb_image loading, samplers, mipmaps | `Pink/Renderer/Texture.h`, `Renderer/OpenGL/OpenGLTexture2D.*`, `Pink/vendor/stb/` |
| 11 | Cameras: perspective/orthographic, orbit controller, resize handling | `Pink/Renderer/Camera.h`, `Renderer/Camera.cpp`, `SandboxApp` orbit + scroll zoom |
| 12 | Lighting: forward rendering, Blinn-Phong → PBR Cook-Torrance (GGX/Schlick) | `Pink/Renderer/Light.h`, `Material.h`, `LightManager.h`, `Sandbox/assets/shaders/Lit_Phong.glsl`, `Lit_PBR.glsl` |
| 13 | Shadows: shadow mapping (directional + point cubemap), PCF, slope-scaled bias | `Pink/Renderer/Framebuffer.h`, `Renderer/ShadowMap.h`, `Renderer/OpenGL/OpenGLFramebuffer.*`, `Sandbox/assets/shaders/Depth.glsl`, `DepthCube.glsl` |
| 14 | Post-processing: HDR (RGBA16F), bloom (separable Gaussian ping-pong), tone mapping (Reinhard/Exponential/ACES), gamma | `Pink/Renderer/PostProcess.h`, `Renderer/Framebuffer.h` (multi-attachment spec), `Sandbox/assets/shaders/Blur.glsl`, `Composite.glsl` |
| 15 | Asset pipeline: VFS mount points, asset handles (FNV-1a), async loading (CPU/GPU split), hot reload, OBJ loader | `Pink/Core/VirtualFileSystem.h`, `Pink/Asset/Asset.h`, `AssetManager.h`, `Asset/TextureAsset.h`, `Pink/Renderer/Mesh.h`, `Sandbox/assets/models/cube.obj`, `Sandbox/assets/textures/checker.ppm` |
| 16 | Scene: entity-component-system from scratch — generational entity handles, sparse-set component pools, views, transform hierarchy, systems | `Pink/Scene/Entity.h`, `Scene/Registry.h`, `Scene/Components.h`, `Scene/Scene.h/.cpp`, `Sandbox/assets/models/floor.obj` |
| 17 | 2D/UI: Dear ImGui integration — dockspace, scene viewport (display texture), hierarchy + inspector panels, input arbitration | `Pink/ImGui/ImGuiLayer.h`, `Core/Application.h` (`OnImGuiRender` hook), `Renderer/PostProcess.h` (editor mode + display target), `SandboxApp` panels |
| 18 | Physics: fixed-step semi-implicit Euler, AABB/sphere narrowphase, impulse + Baumgarte correction, friction/restitution | `Pink/Physics/PhysicsComponents.h`, `Physics/Collision.h/.cpp`, `Physics/PhysicsSystem.h/.cpp`, `SandboxApp` (falling cubes, Space pop, R reset) |
| 19 | Audio: miniaudio backend behind a seam, 32-voice pool + priority stealing, Music/SFX/UI buses, positional audio, ECS emitters, physics contact events | `Pink/Audio/AudioTypes.h`, `Audio/AudioSystem.h/.cpp`, `Audio/AudioComponents.h`, `Physics/PhysicsSystem.h` (ContactEvent), `tools/generate_audio.py` (regenerates `Sandbox/assets/audio/*.wav`) |
| 20 | Scripting: embedded Lua 5.4, per-entity environments, `pink.*` bindings, curated libraries, instruction budget, queued contacts, hot reload | `Pink/Scripting/ScriptSystem.h/.cpp`, `Scripting/ScriptComponents.h`, `Sandbox/assets/scripts/gold_cube.lua` |
| 21 | Animation: skeletal basics — joint hierarchy, bind pose / inverse bind matrices, keyframe tracks (lerp + quaternion slerp), linear-blend skinning (4 influences, bone palette uniform) | `Pink/Animation/Skeleton.h`, `Animation/AnimationClip.h/.cpp`, `Animation/AnimationSystem.h/.cpp`, `Animation/AnimationComponents.h`, `Pink/Renderer/SkinnedMesh.h/.cpp` |
| 22 | Particles: CPU/GPU particle systems — fixed-capacity pools, emission accumulator, cone sampling, swap-remove death, dynamic instance buffer (orphaning), instanced billboards (divisor-1 attributes), additive vs sorted-alpha blending, depth test on / write off | `Pink/Particles/ParticleComponents.h`, `Particles/ParticleSystem.h/.cpp`, `Pink/Renderer/Buffer.h` (instanced layout + dynamic buffers), `Sandbox/assets/shaders/Particle.glsl` |

## Prerequisites

- CMake 3.25+
- A C++20 compiler (MSVC 2022, GCC 12+, or Clang 15+)
- Git (CMake FetchContent clones spdlog and GLFW on first configure)
- Linux: X11 dev packages, e.g. `sudo apt install xorg-dev libglu1-mesa-dev`

Dependencies are fetched automatically — no submodules, no manual installs:
[spdlog](https://github.com/gabime/spdlog) (MIT) · [GLFW](https://github.com/glfw/glfw) (zlib) ·
[Dear ImGui](https://github.com/ocornut/imgui) (MIT) ·
[miniaudio](https://github.com/mackron/miniaudio) (public domain / MIT-0, Lesson 19) ·
[Lua 5.4.9](https://www.lua.org/) (MIT, Lesson 20; official tarball, SHA256-pinned).
The OpenGL loader ([glad](https://github.com/Dav1dde/glad), generated for
gl:core=3.3, license `SPDX-License-Identifier: (WTFPL OR CC0-1.0) AND Apache-2.0`
as stated in its sources) is vendored under `Pink/vendor/glad/` — no Python or
extra downloads needed. Image loading uses [stb_image](https://github.com/nothings/stb)
(public domain / MIT), vendored under `Pink/vendor/stb/`. Their licenses ship
with their sources; this project just links them.

## Build

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --config Debug
./build/bin/Sandbox        # Linux/macOS
# build\bin\Debug\Sandbox.exe  (Windows, multi-config generators)
```

Run the Sandbox: a 1280×720 window renders three lit cubes (red plastic,
brushed steel, gold) falling onto a floor, bouncing, and settling — with
directional and point-light shadows. Each landing thuds at its contact
point (positional audio, Lesson 19), an ambient pad loops on the Music
bus, and the gold cube hums as a positional emitter. Space pops the gold
cube, R resets the drop, **M** mutes; the Audio panel mixes the buses.
The gold cube hops every few seconds once settled and bonus-bounces its
first hard landing — that is `Sandbox/assets/scripts/gold_cube.lua`
(Lesson 20). Edit it while the app runs (try `HOP_INTERVAL = 1.5`);
it hot-reloads within half a second, and a broken edit keeps the
previous version running. Behind the cubes a teal four-joint arm waves
on a looping 2-second keyframe clip (Lesson 21): **A** pauses/resumes
it, and selecting "Animated Arm" in the Hierarchy exposes time
scrubbing, speed (try negative — reverse playback), and loop controls
in the Inspector. A spark fountain (additive, HDR — it blooms) and a
smoke emitter (alpha-blended, sorted) run beside the cubes (Lesson 22):
**P** fires a 160-particle burst, and selecting either emitter in the
Hierarchy exposes rate/lifetime/size sliders plus alive/dropped counts.
The console logs the active renderer backend plus the GPU
vendor/renderer/version string.
**Esc** quits; drag with the mouse to orbit, scroll to zoom (Lesson 11).
**1** selects Blinn-Phong, **2** selects PBR (Lesson 12); **V** toggles
shadows (Lesson 13); **B** toggles bloom, **T** cycles the tone-map operator
(Reinhard → Exponential → ACES), **[** and **]** step exposure ∓0.25 EV
(Lesson 14). Edit `Sandbox/assets/shaders/*.glsl`
while the app runs — shaders hot-reload without restarting (Lesson 8).
The window is now an editor (Lesson 17): dock the panels where you like —
the Viewport shows the scene, the Hierarchy lists the entities (click to
select), the Inspector edits the selected entity's transform and material
live, and the Post panel drives exposure, tone mapping, and bloom with
sliders. Dragging a slider orbits nothing — the panels capture the mouse.

## Project structure

```
Pink/                   # The engine: a static library, namespace Pink::
  src/Pink/
    Core/                # Application, EntryPoint, Log, Assert, Timer,
                         # SubSystem, ServiceLocator
    Memory/              # LinearAllocator, StackAllocator, PoolAllocator,
                         # MemoryService
    Math/                # Vec2/3/4, Mat4, Quat, Transform (header-only,
                         # column-major, right-handed — GLM conventions)
    Platform/            # Window (abstract), KeyCodes, Input,
                         # GLFW/ (the only place GLFW appears)
    Physics/             # Rigidbody/BoxCollider/SphereCollider components,
                         # Collision narrowphase, PhysicsSystem (fixed step)
    Audio/               # AudioSystem (miniaudio seam, voice pool, buses),
                         # AudioTypes, AudioSourceComponent emitters
    Scripting/           # ScriptSystem (Lua 5.4 seam, pink.* bindings),
                         # ScriptComponent (a path; instances live in the system)
    Animation/           # Skeleton (joints, bind pose), AnimationClip
                         # (keyframe tracks), AnimationSystem (sample ->
                         # model pose -> skinning palette), AnimatorComponent
    Particles/           # ParticleEmitterSpec/Component (authoring data),
                         # ParticleSystem (CPU pool sim + instanced
                         # billboard draw, additive/alpha blending)
    Renderer/            # Renderer (static facade), RendererAPI (virtual seam),
                         # Shader, Buffer/VertexArray, Texture (abstractions),
                         # Camera, Light, Material, LightManager, Framebuffer,
                         # ShadowMap, OpenGL/ (the only place glad/GL headers appear)
Sandbox/                 # Demo app: links the engine, owns main() via EntryPoint
  assets/shaders/        # GLSL sources, copied next to the binary at build time
```

**The one architectural rule:** no OpenGL header may appear above the renderer
seam. `glad/gl.h` is included only in `Renderer/OpenGL/*.cpp` files — never in
headers. The day that rule breaks, the "we'll support Vulkan later" plan dies.

## Naming

The engine lives in namespace `Pink::` (short for the Pink Mountain brand —
deliberately terse for live-coding and lecture code). If you ever want it
shorter still, or prefer a different shorthand in your own project, C++
namespace aliases cost nothing:

```cpp
namespace PM = Pink; // your files, your choice — the engine doesn't care
```

## Roadmap

- Lesson 23: Multithreading — job system with work stealing
- Then: Tracy profiling, capstone demo scene.

## Acknowledgments

Design heavily inspired by TheCherno's
[Hazel](https://github.com/TheCherno/Hazel) engine series (Apache-2.0) —
the subsystem, service-locator, and renderer-abstraction shapes follow Hazel's
proven layout, reimplemented here for learning.

## License

MIT — see [LICENSE](LICENSE). Do anything you want with it; a credit line is
appreciated but not required.
