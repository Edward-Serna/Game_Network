cmake_minimum_required(VERSION 3.20)
project(GameNetworking)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Add SDL3 from thirdparty folder
set(SDL_SHARED ON CACHE BOOL "Build SDL3 as a shared library")
set(SDL_STATIC OFF CACHE BOOL "Build SDL3 as a static library")
add_subdirectory(thirdparty/SDL)

add_executable(server src/server/server.cpp)

add_executable(client src/client/client.cpp)

# Link SDL3
target_link_libraries(server PRIVATE SDL3::SDL3)
target_link_libraries(client PRIVATE SDL3::SDL3)

# Link threading library
find_package(Threads REQUIRED)
target_link_libraries(server PRIVATE Threads::Threads)
target_link_libraries(client PRIVATE Threads::Threads)

# Windows-specific linking
if(WIN32)
    target_link_libraries(server PRIVATE ws2_32)
    target_link_libraries(client PRIVATE ws2_32)

    # Enable console window in debug mode
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        set_target_properties(server PROPERTIES LINK_FLAGS "/SUBSYSTEM:CONSOLE")
        set_target_properties(client PROPERTIES LINK_FLAGS "/SUBSYSTEM:CONSOLE")
    endif()
endif()

# Set output directory
set_target_properties(server client
        PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

# Copy SDL3 DLL to output directory on Windows
if(WIN32)
    add_custom_command(TARGET server POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:SDL3::SDL3>
            $<TARGET_FILE_DIR:server>
    )
    add_custom_command(TARGET client POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:SDL3::SDL3>
            $<TARGET_FILE_DIR:client>
    )
endif()