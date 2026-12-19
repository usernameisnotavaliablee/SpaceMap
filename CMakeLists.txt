cmake_minimum_required(VERSION 3.13)
project(spacemap LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(map map.cpp scanner.cpp stats.cpp output.cpp tui.cpp tips.cpp)

if(APPLE)
    target_sources(map PRIVATE macos/scanner.cpp macos/terminal.cpp macos/bundle.cpp macos/history.cpp)
    target_include_directories(map PRIVATE .)
    target_link_options(map PRIVATE -Wl,-dead_strip)
    # Finder starts Terminal in $HOME. A second name for the same binary gives
    # it an explicit launch mode without guessing how a shell invoked "map".
    add_custom_command(TARGET map POST_BUILD
        COMMAND /bin/ln -f "$<TARGET_FILE:map>" "$<TARGET_FILE_DIR:map>/map.command"
        VERBATIM)
    install(TARGETS map RUNTIME DESTINATION bin)
elseif(WIN32)
    target_sources(map PRIVATE mft.cpp)
    target_link_libraries(map PRIVATE kernel32)
    target_compile_definitions(map PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(map PRIVATE -finput-charset=UTF-8)
    if(MINGW)
        target_link_options(map PRIVATE -municode -static)
    endif()
else()
    message(FATAL_ERROR "SpaceMap supports macOS and Windows")
endif()
