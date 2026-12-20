cmake_minimum_required(VERSION 3.20)

if(APPLE)
    if(NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET OR CMAKE_OSX_DEPLOYMENT_TARGET STREQUAL "")
        set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS deployment version")
    endif()
    if(NOT DEFINED CMAKE_OSX_ARCHITECTURES OR CMAKE_OSX_ARCHITECTURES STREQUAL "")
        set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Build universal macOS binary (Apple Silicon + Rosetta/Intel)")
    endif()
endif()

project(CoralOverlay LANGUAGES CXX)

if(APPLE)
    enable_language(OBJCXX)
endif()

set(CORAL_COMMON_SOURCES
    config.cpp
    coral_stats.cpp
    discord.cpp
    draw.cpp
    frame.cpp
    game.cpp
    http.cpp
    java.cpp
    logger.cpp
    mappings.cpp
    menu.cpp
    modern.cpp
    name_tag.cpp
    overlay.cpp
)

if(APPLE)
    set(CORAL_PLATFORM_SOURCES
        entry_mac.cpp
        input_mac.mm
        render_hook_mac.mm
    )
elseif(WIN32)
    set(CORAL_PLATFORM_SOURCES
        dllmain.cpp
        input.cpp
        render_hook.cpp
    )
else()
    message(FATAL_ERROR "Unsupported platform: CoralOverlay supports macOS and Windows.")
endif()

add_library(CoralOverlay SHARED
    ${CORAL_COMMON_SOURCES}
    ${CORAL_PLATFORM_SOURCES}
)

target_include_directories(CoralOverlay PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

set_target_properties(CoralOverlay PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

if(APPLE)
    set_target_properties(CoralOverlay PROPERTIES
        OBJCXX_STANDARD 20
        OBJCXX_STANDARD_REQUIRED ON
        OBJCXX_EXTENSIONS OFF
    )
    set_source_files_properties(input_mac.mm render_hook_mac.mm PROPERTIES
        COMPILE_OPTIONS "-fno-objc-arc"
    )
    find_package(CURL REQUIRED)
    target_link_libraries(CoralOverlay PRIVATE
        CURL::libcurl
        "-framework Cocoa"
        "-framework OpenGL"
        "-framework ApplicationServices"
        "-framework CoreText"
        "-framework CoreGraphics"
    )
    find_program(CODESIGN_EXECUTABLE codesign)
    if(CODESIGN_EXECUTABLE)
        add_custom_command(TARGET CoralOverlay POST_BUILD
            COMMAND "${CODESIGN_EXECUTABLE}" --force --sign - "$<TARGET_FILE:CoralOverlay>"
            COMMENT "Ad-hoc signing libCoralOverlay.dylib"
        )
    endif()
elseif(WIN32)
    target_compile_definitions(CoralOverlay PRIVATE
        CORALOVERLAY_EXPORTS
        _WINDOWS
        _USRDLL
        _CRT_SECURE_NO_WARNINGS
        WIN32_LEAN_AND_MEAN
    )
    target_link_libraries(CoralOverlay PRIVATE
        opengl32
        gdi32
        user32
        winhttp
        bcrypt
        shell32
        ole32
    )
endif()
