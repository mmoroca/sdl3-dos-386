cmake_minimum_required(VERSION 3.16)
# by @mmoroca & Arena.AI 2026 (http://arena.ai/)
project(sdl3_dos_386 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# Apply strict i386 ISA + code-size flags before configuring SDL3 so every object
# fits inside a 2 MB 80386SX without CWSDPMI disk paging (CWSDPMI.SWP).
# -fomit-frame-pointer frees EBP on i386 for tighter, faster loops.
if(CMAKE_SYSTEM_NAME STREQUAL "DOS")
    add_compile_options(
        -Os
        -DNDEBUG
        -march=i386
        -mtune=i386
        -fomit-frame-pointer
        -fno-tree-dse
        -fno-dse
        -ffunction-sections
        -fdata-sections
        -DSDL_LEAN_AND_MEAN=1
        -DSDL_HAVE_BLIT_1=1
    )
endif()

# Static DOS build with unused SDL3 subsystems compiled out to cut RAM by ~67%.
set(SDL_SHARED OFF CACHE BOOL "Build SDL shared library" FORCE)
set(SDL_STATIC ON CACHE BOOL "Build SDL static library" FORCE)
set(SDL_AUDIO ON CACHE BOOL "Build SDL audio support" FORCE)
set(SDL_VIDEO ON CACHE BOOL "Build SDL video support" FORCE)
set(SDL_JOYSTICK ON CACHE BOOL "Build SDL joystick support" FORCE)
set(SDL_RENDER OFF CACHE BOOL "Build SDL 2D render subsystem" FORCE)
set(SDL_GPU OFF CACHE BOOL "Build SDL GPU subsystem" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "Build SDL camera subsystem" FORCE)
set(SDL_HAPTIC OFF CACHE BOOL "Build SDL haptic subsystem" FORCE)
set(SDL_SENSOR OFF CACHE BOOL "Build SDL sensor subsystem" FORCE)
set(SDL_DIALOG OFF CACHE BOOL "Build SDL dialog subsystem" FORCE)
set(SDL_TRAY OFF CACHE BOOL "Build SDL tray subsystem" FORCE)
set(SDL_PROCESS OFF CACHE BOOL "Build SDL process subsystem" FORCE)
set(SDL_HIDAPI OFF CACHE BOOL "Build SDL HIDAPI support" FORCE)
if(CMAKE_SYSTEM_NAME STREQUAL "DOS")
    set(SDL_DISKAUDIO OFF CACHE BOOL "Support disk audio driver" FORCE)
    set(SDL_DUMMYAUDIO OFF CACHE BOOL "Support dummy audio driver" FORCE)
    set(SDL_DUMMYVIDEO OFF CACHE BOOL "Support dummy video driver" FORCE)
endif()
set(SDL_OPENGL OFF CACHE BOOL "Include OpenGL support" FORCE)
set(SDL_OPENGLES OFF CACHE BOOL "Include OpenGL ES support" FORCE)
set(SDL_ASSEMBLY OFF CACHE BOOL "Enable SIMD assembly routines" FORCE)
set(SDL_TESTS OFF CACHE BOOL "Build SDL tests" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "Build SDL examples" FORCE)

# SDL3 remains an external submodule / directory and is never vendored or modified.
set(SDL3_DOS_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/SDL" CACHE PATH
    "Path to the SDL3 source tree containing the DOS backend")
if(NOT EXISTS "${SDL3_DOS_SOURCE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR
        "SDL3 sources were not found at '${SDL3_DOS_SOURCE_DIR}'. "
        "Clone https://github.com/libsdl-org/SDL into SDL/ or set "
        "-DSDL3_DOS_SOURCE_DIR=/path/to/SDL.")
endif()
add_subdirectory("${SDL3_DOS_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/SDL" EXCLUDE_FROM_ALL)

# Shared 80386 low-memory & hardware compatibility layer.
add_library(dos_compat OBJECT dos_compat.c)
target_link_libraries(dos_compat PUBLIC SDL3::SDL3)
if(CMAKE_SYSTEM_NAME STREQUAL "DOS")
    target_link_options(dos_compat PUBLIC
        "-Wl,--gc-sections"
        "-Wl,--wrap=DOS_HookInterrupt"
        "-Wl,--wrap=DOS_UnhookInterrupt"
        "-Wl,--wrap=__dpmi_int"
        "-Wl,--wrap=SDL_SendKeyboardKey"
        "-Wl,--wrap=SDL_SendKeyboardText"
        "-Wl,--wrap=DOSVESA_SetDisplayMode"
        "-Wl,--wrap=DOSVESA_UpdateWindowFramebuffer"
        "-Wl,--wrap=SDL_SYS_DelayNS")
    if(NOT "${CMAKE_EXE_LINKER_FLAGS}" MATCHES "-lemu")
        target_link_options(dos_compat PUBLIC
            "-Wl,--whole-archive" "-lemu" "-Wl,--no-whole-archive")
    endif()
endif()

set(SDL3_386_TARGETS
    hello
    mistify
    sbtest
    modplay
    showcase
    shooter
    fontdemo
    skyhop
    tetsdl3
    vtest
    inputdmo
    dino
)

add_executable(hello main.c)
add_executable(mistify mistify.c)
add_executable(sbtest soundtest.c)
add_executable(modplay modplay.c)
add_executable(showcase showcase.c)
add_executable(shooter shooter.c)
add_executable(fontdemo fontdemo.c)
add_executable(skyhop skyhop.c)
add_executable(tetsdl3 tetrisdl3.c)
add_executable(vtest vtest.c)
add_executable(inputdmo inputdmo.c)
add_executable(dino dinorun.c)

target_compile_options(skyhop PRIVATE -Wall -Wextra -Werror)
target_compile_options(tetsdl3 PRIVATE -Wall -Wextra -Werror)
target_compile_options(vtest PRIVATE -Wall -Wextra -Werror)
target_compile_options(inputdmo PRIVATE -Wall -Wextra -Werror)

foreach(tgt IN LISTS SDL3_386_TARGETS)
    target_link_libraries(${tgt} PRIVATE dos_compat)
    if(CMAKE_SYSTEM_NAME STREQUAL "DOS" AND CMAKE_STRIP)
        add_custom_command(TARGET ${tgt} POST_BUILD
            COMMAND "${CMAKE_STRIP}" --strip-all "$<TARGET_FILE:${tgt}>"
            COMMENT "Stripping symbols from ${tgt}.exe for fast 386 disk startup")
    endif()
endforeach()

file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/Images"
     DESTINATION "${CMAKE_CURRENT_BINARY_DIR}")
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/SHOWCASE"
     DESTINATION "${CMAKE_CURRENT_BINARY_DIR}")
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/SPLASH"
     DESTINATION "${CMAKE_CURRENT_BINARY_DIR}")
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/TETRIS"
     DESTINATION "${CMAKE_CURRENT_BINARY_DIR}")

add_custom_command(TARGET showcase POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/SHOWCASE"
            "${CMAKE_CURRENT_BINARY_DIR}/SHOWCASE")
add_custom_command(TARGET shooter POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/SHOWCASE"
            "${CMAKE_CURRENT_BINARY_DIR}/SHOWCASE")
add_custom_command(TARGET skyhop POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory
            "${CMAKE_CURRENT_BINARY_DIR}/Images/PLATFORM"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/Images/PLATFORM"
            "${CMAKE_CURRENT_BINARY_DIR}/Images/PLATFORM")

add_custom_target(tetsdl3_assets
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/SPLASH"
            "${CMAKE_CURRENT_BINARY_DIR}/SPLASH"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/TETRIS"
            "${CMAKE_CURRENT_BINARY_DIR}/TETRIS"
    COMMAND "${CMAKE_COMMAND}" -E remove -f
            "${CMAKE_CURRENT_BINARY_DIR}/TETRIS/MENU.BMP"
    COMMENT "Refreshing TETRISDL3 splash, art, and audio assets")
add_dependencies(tetsdl3 tetsdl3_assets)

foreach(splash_game IN ITEMS dino shooter skyhop)
    add_custom_command(TARGET ${splash_game} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
                "${CMAKE_CURRENT_SOURCE_DIR}/SPLASH"
                "${CMAKE_CURRENT_BINARY_DIR}/SPLASH")
endforeach()
