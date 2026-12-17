# Code shared by clients, servers and tools: math, data structures, networking, physics, file I/O, time.

file(GLOB_RECURSE SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")

# C sources too (cJSON).
file(GLOB_RECURSE CSOURCES "${CMAKE_CURRENT_SOURCE_DIR}/*.c")
list(APPEND SOURCES ${CSOURCES})

add_library(Moksha_Shared STATIC ${SOURCES})

target_include_directories(Moksha_Shared PUBLIC ${PROJECT_SOURCE_DIR})

# PUBLIC, so anything linking shared can use logging directly.
target_link_libraries(Moksha_Shared PUBLIC Moksha_Options Moksha_Logging)

# Matrix conventions (row- or column-major, clip space) follow the windowed client's graphics API.
if(MOKSHA_GRAPHICS_API_DEFINE)
    target_compile_definitions(Moksha_Shared PRIVATE ${MOKSHA_GRAPHICS_API_DEFINE})
endif()

# Job system worker threads. The web build has no threads: JobSystem runs every job inline there.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Emscripten")
    find_package(Threads REQUIRED)
    target_link_libraries(Moksha_Shared PUBLIC Threads::Threads)
endif()

if(WIN32)
    # Winsock, used by the sockets. PUBLIC so every program linking shared gets it too.
    target_link_libraries(Moksha_Shared PUBLIC Ws2_32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Android")
    # The asset manager (platform/assets_android.cpp).
    target_link_libraries(Moksha_Shared PUBLIC android)
endif()
