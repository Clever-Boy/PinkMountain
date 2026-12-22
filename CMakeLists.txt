cmake_minimum_required(VERSION 3.25)

project(PinkMountain VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

# --- spdlog (logging foundation, Lesson 1) ---
FetchContent_Declare(
    spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG v1.15.3
)

# --- GLFW 3.4 (window creation, input, GL context — Lesson 6) ---
FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG 3.4
)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)

# --- glad (OpenGL function loader — Lesson 7) ---
# glad's sources are GENERATED (gl:core=3.3) and vendored under Pink/vendor/glad,
# the same approach Hazel uses. Vendoring keeps the exact loader version
# reproducible and needs no Python or extra downloads at configure time.
# To regenerate (e.g. for a newer GL version): pip install glad2, then
#   python -m glad --api "gl:core=3.3" --out-path <tmp> c
# and copy <tmp>/{include,src} over Pink/vendor/glad/.

# --- Dear ImGui 1.91.9b-docking (editor UI — Lesson 17) ---
# No CMake target ships in the repo (it's a library, not a project), so we
# declare the sources here and build the static lib in Pink/CMakeLists.txt.
# Docking lives in ImGui's separate docking branch, NOT the regular release:
# the plain v1.91.9b tag has no ImGuiConfigFlags_DockingEnable/DockSpace API.
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.9b-docking
)

# --- miniaudio 0.11.25 (audio device, decoding, mixing, 3D — Lesson 19) ---
# Pinned by commit (the 0.11.25 release commit) for reproducibility.
# SOURCE_SUBDIR points at a directory with no CMakeLists.txt on purpose:
# we want miniaudio's SOURCES only and build miniaudio.c ourselves in
# Pink/CMakeLists.txt (the imgui pattern), instead of inheriting
# whatever targets/examples upstream's build defines.
FetchContent_Declare(
    miniaudio
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG 9634bedb5b5a2ca38c1ee7108a9358a4e233f14d
    SOURCE_SUBDIR cmake-sources-only
)

# --- Lua 5.4.9 (scripting VM — Lesson 20) ---
# The official tarball, pinned by SHA256. 5.4.9 is the final 5.4
# release; 5.5 exists, but 5.4 is the version the ecosystem (sol2,
# LuaJIT's dialect, most game code in the wild) targets, and its C
# API is the one worth learning first. SOURCE_SUBDIR points at a
# directory with no CMakeLists.txt on purpose (the miniaudio trick):
# Lua ships a Makefile, not CMake, so we take the SOURCES and build
# the static lib ourselves in Pink/CMakeLists.txt.
FetchContent_Declare(
    lua
    URL https://www.lua.org/ftp/lua-5.4.9.tar.gz
    URL_HASH SHA256=2335b6c582a52654f94612bf10d2f4672805d05329aa6568b1d8cd9e5c6fb8e6
    SOURCE_SUBDIR cmake-sources-only
)

FetchContent_MakeAvailable(spdlog glfw imgui miniaudio lua)

add_subdirectory(Pink)
add_subdirectory(Sandbox)
add_subdirectory(PinkHell)
