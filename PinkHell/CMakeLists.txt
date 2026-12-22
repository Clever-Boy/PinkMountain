add_executable(PinkHell src/PinkHellApp.cpp)
target_link_libraries(PinkHell PRIVATE Pink)
set_target_properties(PinkHell PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
