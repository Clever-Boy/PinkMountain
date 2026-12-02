file(GLOB_RECURSE PINK_SOURCES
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

target_link_libraries(Pink
    PUBLIC spdlog::spdlog imgui
    PRIVATE glfw glad stb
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
