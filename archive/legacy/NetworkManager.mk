# app/src/main/jni/NetworkManager.mk
# Standalone non-root libNetworkManager.so (Wasteland Story Menu by Maxleverup2, zero LibTool UI)
LOCAL_PATH := $(call my-dir)
MY_ROOT_PATH := $(LOCAL_PATH)

include $(MY_ROOT_PATH)/Dobby/Android.mk

LOCAL_PATH := $(MY_ROOT_PATH)

include $(CLEAR_VARS)

LOCAL_MODULE := NetworkManager

WS_EDITION ?= 2

LOCAL_CFLAGS := -w -s -Wno-error=format-security -fvisibility=hidden -fpermissive -fexceptions -DWS_EDITION=$(WS_EDITION)

LOCAL_CPPFLAGS := -w -s -Wno-error=format-security \
    -fvisibility=hidden \
    -std=c++17 \
    -Wno-error=c++11-narrowing \
    -fpermissive \
    -fexceptions \
    -fno-use-cxa-atexit \
    -DWS_EDITION=$(WS_EDITION)

LOCAL_LDFLAGS += -Wl,--gc-sections,--strip-all -Wl,-z,max-page-size=16384
LOCAL_LDLIBS := \
    -llog \
    -landroid \
    -lEGL \
    -lGLESv2 \
    -ldl \
    -latomic \
    -lz \
    -lm \
    -lc

LOCAL_ARM_MODE := arm

LOCAL_C_INCLUDES += $(MY_ROOT_PATH)
LOCAL_C_INCLUDES += $(MY_ROOT_PATH)/imgui
LOCAL_C_INCLUDES += $(MY_ROOT_PATH)/Dobby
LOCAL_C_INCLUDES += $(MY_ROOT_PATH)/Dobby/include

LOCAL_STATIC_LIBRARIES := dobby

LOCAL_SRC_FILES := \
    NetworkManagerMain.cpp \
    Menu/ImGui.cpp \
    Menu/SurfaceOverlay.cpp \
    Tool/Keyboard.cpp \
    Tool/Unity.cpp \
    Includes/Utils.cpp \
    Includes/Logger.cpp \
    KittyMemory/KittyMemory.cpp \
    KittyMemory/MemoryPatch.cpp \
    KittyMemory/MemoryBackup.cpp \
    KittyMemory/KittyUtils.cpp \
    Il2cpp/Il2cpp.cpp \
    Il2cpp/il2cpp-class.cpp \
    Il2cpp/xdl/xdl.c \
    Il2cpp/xdl/xdl_iterate.c \
    Il2cpp/xdl/xdl_linker.c \
    Il2cpp/xdl/xdl_lzma.c \
    Il2cpp/xdl/xdl_util.c \
    imgui/imgui_widgets.cpp \
    imgui/imgui_draw.cpp \
    imgui/imgui.cpp \
    imgui/imgui_tables.cpp \
    imgui/backends/imgui_impl_opengl3.cpp \
    imgui/backends/imgui_impl_android.cpp

include $(BUILD_SHARED_LIBRARY)
