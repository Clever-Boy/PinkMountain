# CONFIGURE_DEPENDS: re-glob when files are added, so a new lesson's
# .cpp is picked up by a plain rebuild instead of needing a manual
# re-configure (the Lesson 19 quality-of-life fix).
file(GLOB_RECURSE PINK_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

add_library(Pink STATIC ${PINK_SOURCES})

target_include_directories(Pink PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")

# Vendored glad loader (see root CMakeLists.txt): a real target with PUBLIC
# headers, so `#include <glad/gl.h>` resolves for anything linking Pink.
add_library(glad STATIC vendor/glad/src/gl.c)
target_include_directories(glad PUBLIC vendor/glad/include)

# Vendored stb_image (Lesson 10): single-header image loader, compiled once
# as C++. stb_image.cpp #defines STB_IMAGE_IMPLEMENTATION exactly once —
# the header alone in any other TU is just declarations.
add_library(stb STATIC vendor/stb/stb_image.cpp)
target_include_directories(stb PUBLIC vendor/stb)

# Dear ImGui (Lesson 17): the repo ships no CMake target, so we build the
# static lib ourselves from the core files + the two backends we use.
# Backends are used UNMODIFIED (see ImGuiLayer.cpp) — do not copy them into
# our tree and edit them, or upgrading ImGui becomes a merge.
#   imgui_impl_glfw.cpp    — platform backend (input, windowing, timing)
#   imgui_impl_opengl3.cpp — renderer backend (ImDrawData -> GL calls)
# IMGUI_IMPL_OPENGL_LOADER_GLAD tells the OpenGL3 backend to use our
# vendored glad loader (Lesson 7) instead of its own GL header dance.
add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
)
target_include_directories(imgui PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_compile_definitions(imgui PUBLIC IMGUI_IMPL_OPENGL_LOADER_GLAD)
target_link_libraries(imgui PUBLIC glfw glad)

# miniaudio (Lesson 19): one C file, built as its own static lib.
# The include directory is PUBLIC on THIS target so AudioSystem.cpp can
# #include <miniaudio.h>; Pink links it PRIVATE, so the header never
# leaks into Sandbox or any other consumer (the glad seam rule).
add_library(miniaudio STATIC ${miniaudio_SOURCE_DIR}/miniaudio.c)
target_include_directories(miniaudio PUBLIC ${miniaudio_SOURCE_DIR})
if(WIN32)
    # WASAPI is COM: ole32 for CoCreateInstance/PropVariant, winmm for
    # the legacy fallback backend. MSVC gets these via #pragma comment
    # in the header; MinGW/MSYS2 needs them named explicitly.
    target_link_libraries(miniaudio PUBLIC ole32 winmm)
elseif(APPLE)
    target_link_libraries(miniaudio PUBLIC
        "-framework CoreAudio" "-framework AudioToolbox" "-framework CoreFoundation")
elseif(UNIX)
    # ALSA/PulseAudio are dlopen'd at runtime; pthread + libm are not.
    target_link_libraries(miniaudio PUBLIC dl pthread m)
endif()

# Lua 5.4 (Lesson 20): ~30 C files, built as our own static lib.
# lua.c / luac.c are the standalone interpreter and bytecode compiler
# (they define main()) — excluded; we embed the library only.
# The sources are compiled as C++ ON PURPOSE: Lua then raises errors
# as C++ exceptions instead of longjmp, so a script error unwinds
# through our binding frames and runs destructors instead of
# skipping them. (lua.h still declares a C-linkage API.)
# Include dir is PUBLIC on THIS target so ScriptSystem.cpp can
# #include <lua.h>; Pink links it PRIVATE, so Lua headers never
# leak into Sandbox (the glad/miniaudio seam rule).
file(GLOB LUA_SOURCES "${lua_SOURCE_DIR}/src/*.c")
list(REMOVE_ITEM LUA_SOURCES
    "${lua_SOURCE_DIR}/src/lua.c"
    "${lua_SOURCE_DIR}/src/luac.c")
set_source_files_properties(${LUA_SOURCES} PROPERTIES LANGUAGE CXX)
add_library(lua STATIC ${LUA_SOURCES})
target_include_directories(lua PUBLIC "${lua_SOURCE_DIR}/src")
if(UNIX AND NOT APPLE)
    target_link_libraries(lua PUBLIC m dl)
endif()

target_link_libraries(Pink
    PUBLIC spdlog::spdlog imgui
    PRIVATE glfw glad stb miniaudio lua
)

# Debug asserts (PM_CORE_ASSERT / PM_ASSERT) compile out in Release.
target_compile_definitions(Pink PUBLIC
    $<$<CONFIG:Debug>:PM_ENABLE_ASSERTS>
)

if(MSVC)
    target_compile_options(Pink PRIVATE /W4)
else()
    target_compile_options(Pink PRIVATE -Wall -Wextra)
endif()
