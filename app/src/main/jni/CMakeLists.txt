cmake_minimum_required(VERSION 3.10)

project(Tool)

# Set the C++ standard to C++20
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Add flags
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -s -Wno-error=format-security -fvisibility=hidden -fpermissive -fexceptions -Wno-error=c++11-narrowing -Wall")
set(LINKER_FLAGS "-ffixed-x18 -Wl,--hash-style=both")
set(C_FLAGS "-Werror=format -fdata-sections -ffunction-sections")

# print out compiler information
message("CMAKE_CXX_COMPILER_ID: ${CMAKE_CXX_COMPILER_ID}")
message("CMAKE_CXX_COMPILER_VERSION: ${CMAKE_CXX_COMPILER_VERSION}")
message("${CMAKE_BINARY_DIR}")
message("${CMAKE_CURRENT_LIST_DIR}")

set(C_FLAGS "${C_FLAGS} -O3 -fvisibility=hidden -fvisibility-inlines-hidden")
set(LINKER_FLAGS "${LINKER_FLAGS} -Wl,-exclude-libs,ALL -Wl,--gc-sections -Wl,--strip-all")

if (NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
    # set(C_FLAGS "${C_FLAGS} -O2 -fvisibility=hidden -fvisibility-inlines-hidden")
    # set(LINKER_FLAGS "${LINKER_FLAGS} -Wl,-exclude-libs,ALL -Wl,--gc-sections -Wl,--strip-all")
    # set(DOBBY_DEBUG OFF)
    message("Release Mode")
else ()
    # set(C_FLAGS "${C_FLAGS} -O2")
    # set(LINKER_FLAGS "${LINKER_FLAGS}")
    message("Debug Mode")
    add_compile_definitions(__DEBUG__)
endif ()
set(USE_FRIDA ON)

set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} ${C_FLAGS}")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${C_FLAGS}")

set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} ${LINKER_FLAGS}")

set(DOBBY_GENERATE_SHARED OFF)

include(FetchContent)

set(ASMJIT_STATIC TRUE)
# Fetch AsmJit
# FetchContent_Declare(
#      asmjit
#      GIT_REPOSITORY https://github.com/asmjit/asmjit.git
#      GIT_TAG a32_port  # You can specify a release tag or commit hash here
# )

# FetchContent_GetProperties(asmjit)
# if (NOT asmjit_POPULATED)
#      FetchContent_Populate(asmjit)
#      add_subdirectory(${asmjit_SOURCE_DIR} ${asmjit_BINARY_DIR})
# endif()

# set_target_properties(asmjit PROPERTIES COMPILE_OPTIONS "-w")

# Set(ASMJIT_EMBED TRUE)
# add_definitions(-DASMJIT_STATIC)

# Add the source files
set(SRC_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(LOCAL_SRC_FILES
        Main.cpp
        Menu/ImGui.cpp
        Menu/Theme.cpp
        Menu/AnimatedBg.cpp
        Menu/Icons.cpp
        Menu/Layout.cpp
        Tool/Keyboard.cpp
        Tool/Tool.cpp
        Tool/Util.cpp
        Tool/Patcher.cpp
        Tool/PatchPresets.cpp
        Tool/Disassembler.cpp
        Tool/Pseudocode.cpp
        Tool/ModMenuGenerator.cpp
        Tool/AnalysisBridge.cpp
        Tool/Inspector.cpp
        Tool/Backups.cpp
        Tool/ObjectScanner.cpp
        Tool/Tracer.cpp
        Tool/LuaRunner.cpp
        Tool/AiAgent.cpp
        Tool/Esp.cpp
        Tool/Chams.cpp
        Tool/DemoMode.cpp
        Tool/PopUpSelector.cpp
        Tool/ClassesTab.cpp
        Tool/Unity.cpp
        lua/src/lapi.c
        lua/src/lauxlib.c
        lua/src/lbaselib.c
        lua/src/lcode.c
        lua/src/lcorolib.c
        lua/src/lctype.c
        lua/src/ldblib.c
        lua/src/ldebug.c
        lua/src/ldo.c
        lua/src/ldump.c
        lua/src/lfunc.c
        lua/src/lgc.c
        lua/src/linit.c
        lua/src/liolib.c
        lua/src/llex.c
        lua/src/lmathlib.c
        lua/src/lmem.c
        lua/src/loadlib.c
        lua/src/lobject.c
        lua/src/lopcodes.c
        lua/src/loslib.c
        lua/src/lparser.c
        lua/src/lstate.c
        lua/src/lstring.c
        lua/src/lstrlib.c
        lua/src/ltable.c
        lua/src/ltablib.c
        lua/src/ltm.c
        lua/src/lundump.c
        lua/src/lutf8lib.c
        lua/src/lvm.c
        lua/src/lzio.c
        Includes/Utils.cpp
        Includes/Logger.cpp
        KittyMemory/KittyMemory.cpp
        KittyMemory/MemoryPatch.cpp
        KittyMemory/MemoryBackup.cpp
        KittyMemory/KittyUtils.cpp
        Il2cpp/Il2cpp.cpp
        Il2cpp/il2cpp-class.cpp
        Il2cpp/xdl/xdl.c
        Il2cpp/xdl/xdl_iterate.c
        Il2cpp/xdl/xdl_linker.c
        Il2cpp/xdl/xdl_lzma.c
        Il2cpp/xdl/xdl_util.c
        # imgui/backends/imgui_impl_opengl3.cpp
        # imgui/backends/imgui_impl_android.cpp
        # imgui/imgui.cpp
        # imgui/imgui_draw.cpp
        # imgui/imgui_demo.cpp
        # imgui/imgui_tables.cpp
        # imgui/imgui_widgets.cpp
)

# Add include directories
include_directories(${SRC_DIR})

# Lua 5.4.7 (vendored, see lua/README-LUA.txt): POSIX flavour. Do NOT use
# LUA_USE_ANDROID — it is not an official Lua define.
add_compile_definitions(LUA_USE_POSIX)

add_subdirectory(asmjit)
# target_compile_options(dobby_static PRIVATE -w)
add_subdirectory(Dobby)
# set_target_properties(dobby_static PROPERTIES COMPILE_OPTIONS "-w")
add_subdirectory(imgui)
# set_target_properties(imgui PROPERTIES COMPILE_OPTIONS "-w")


set(JSON_BuildTests OFF CACHE INTERNAL "")

add_subdirectory(json)

function(add_my_library LIB_NAME)
    set(LOCAL_SRC_FILES ${ARGN})

    if(USE_FRIDA)
        add_definitions(-DUSE_FRIDA)
        include_directories(${CMAKE_SOURCE_DIR}/Frida/${CMAKE_ANDROID_ARCH_ABI})
        include_directories(${CMAKE_SOURCE_DIR}/Frida/gumpp)
        set(LOCAL_SRC_FILES ${LOCAL_SRC_FILES}
            Frida/gumpp/runtime.cpp
            Frida/gumpp/backtracer.cpp
            Frida/gumpp/interceptor.cpp
            Frida/gumpp/invocationlistener.cpp
            Frida/gumpp/returnaddress.cpp
            Tool/Frida.cpp
        )
        add_library(${LIB_NAME} SHARED ${LOCAL_SRC_FILES})
        # WS7 (30 Nov 2026, bug Capstone di device): USE_FRIDA juga
        # ditempel PER TARGET, bukan hanya lewat add_definitions() di
        # atas (directory-scope — rapuh terhadap urutan/penyusunan
        # ulang dan tidak terlihat di COMPILE_DEFINITIONS target).
        # Duplikat -DUSE_FRIDA (directory + target) tidak berbahaya
        # (nilai sama). Ini HARDENING, bukan akar masalah: verifikasi
        # host membuktikan add_definitions() yang lama SUDAH sampai ke
        # kedua target (lihat REDESIGN §17) — akar masalahnya .so usang
        # di HP (string "not available - hex dump only" sudah tidak
        # ada di source saat ini). Yang wajib: rebuild CI dari head
        # sekarang + inject ulang libTool.so yang segar.
        target_compile_definitions(${LIB_NAME} PRIVATE USE_FRIDA)
        target_link_libraries(${LIB_NAME}
            log
            android
            EGL
            GLESv3
            dobby_static
            nlohmann_json::nlohmann_json
            asmjit::asmjit
            imgui
            ${CMAKE_SOURCE_DIR}/Frida/${CMAKE_ANDROID_ARCH_ABI}/libfrida-gum.a
        )
    else()
        add_library(${LIB_NAME} SHARED ${LOCAL_SRC_FILES})
        target_link_libraries(${LIB_NAME}
            log
            android
            EGL
            GLESv3
            dobby_static
            nlohmann_json::nlohmann_json
            asmjit::asmjit
            imgui
        )
    endif()
endfunction()

add_my_library(${CMAKE_PROJECT_NAME} ${LOCAL_SRC_FILES})

if (NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_my_library(${CMAKE_PROJECT_NAME}_fix_input ${LOCAL_SRC_FILES})
    target_compile_definitions(${CMAKE_PROJECT_NAME}_fix_input PRIVATE LIB_INPUT)
endif()

if(EXISTS "${CMAKE_BINARY_DIR}/compile_commands.json")
  if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
    # Windows platform detected, perform a copy operation safely
    file(COPY "${CMAKE_BINARY_DIR}/compile_commands.json" DESTINATION "${CMAKE_SOURCE_DIR}")
  else()
    # For non-Windows platforms, create a symbolic link
    file(CREATE_LINK "${CMAKE_BINARY_DIR}/compile_commands.json" "${CMAKE_SOURCE_DIR}/compile_commands.json" SYMBOLIC)
  endif()
endif()