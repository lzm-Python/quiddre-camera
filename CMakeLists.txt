cmake_minimum_required(VERSION 3.16)
project(quiddre_camera LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(QC_VERSION "0.2.0")

option(QC_NO_LIBCAMERA "不链接 libcamera，仅用于桌面调界面" OFF)

find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)

pkg_check_modules(JPEG REQUIRED IMPORTED_TARGET libjpeg)
pkg_check_modules(FREETYPE IMPORTED_TARGET freetype2)

# ---------------- LVGL 9 ----------------
include(FetchContent)
set(LV_CONF_PATH ${CMAKE_CURRENT_SOURCE_DIR}/lv_conf.h CACHE STRING "" FORCE)
FetchContent_Declare(lvgl
    GIT_REPOSITORY https://github.com/lvgl/lvgl.git
    GIT_TAG        v9.2.2
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(lvgl)

# 让 LVGL 从工程根目录找 lv_conf.h
target_compile_definitions(lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE)
target_include_directories(lvgl PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# ---------------- 目标程序 ----------------
add_executable(qcamera
    src/main.cpp
    src/cam/frame_convert.cpp
    src/cam/libcamera_backend.cpp
    src/cam/v4l2_backend.cpp
    src/cam/h264_encoder.cpp
    src/ui/ui.cpp
    src/ui/fbdev.cpp
    src/ui/input_evdev.cpp
    src/ui/input_touch.cpp
    src/store/media_store.cpp
    src/store/mp4_muxer.cpp
    src/store/qiveo.cpp
    src/store/recorder.cpp
    src/net/http_server.cpp
)

target_include_directories(qcamera PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(qcamera PRIVATE lvgl PkgConfig::JPEG Threads::Threads)

if(FREETYPE_FOUND)
    target_compile_definitions(qcamera PRIVATE QC_HAVE_FREETYPE=1)
    target_link_libraries(qcamera PRIVATE PkgConfig::FREETYPE)
endif()

if(NOT QC_NO_LIBCAMERA)
    pkg_check_modules(LIBCAMERA IMPORTED_TARGET libcamera)
    if(LIBCAMERA_FOUND)
        target_compile_definitions(qcamera PRIVATE QC_HAVE_LIBCAMERA=1)
        target_link_libraries(qcamera PRIVATE PkgConfig::LIBCAMERA)
    else()
        message(WARNING "未找到 libcamera：相机后端将编译为空实现，界面仍可跑")
    endif()
endif()

target_compile_options(qcamera PRIVATE -Wall -Wextra -Wno-unused-parameter)
