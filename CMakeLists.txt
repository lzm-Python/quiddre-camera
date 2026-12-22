cmake_minimum_required(VERSION 3.16)
project(qcamera CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBJPEG REQUIRED libjpeg)

# libcamera 在 Pi OS 上是 pkg-config 包；找不到就跳过该后端
pkg_check_modules(LIBCAMERA libcamera)
if(LIBCAMERA_FOUND)
  message(STATUS "libcamera 已找到")
else()
  message(WARNING "未找到 libcamera，将只编译骨架版本")
endif()

pkg_check_modules(FREETYPE freetype2)

# LVGL 9：本地子目录优先，否则用系统安装
set(LVGL_DIR "${CMAKE_SOURCE_DIR}/third_party/lvgl" CACHE PATH "LVGL 源码目录")
if(EXISTS "${LVGL_DIR}/lvgl.h")
  set(LVGL_SRC "${LVGL_DIR}")
  set(LVGL_INC "${LVGL_DIR}")
  set(LVGL_EMBEDDED ON)
else()
  find_path(LVGL_INC lvgl.h PATHS /usr/local/include /usr/include /usr/include/lvgl)
  if(NOT LVGL_INC)
    message(FATAL_ERROR "找不到 lvgl.h，请把 LVGL 9.2 源码放到 third_party/lvgl 或安装到系统")
  endif()
  set(LVGL_EMBEDDED OFF)
endif()

set(LV_CONF_PATH "${CMAKE_SOURCE_DIR}/lv_conf.h" CACHE STRING "")

set(SRC
  src/main.cpp
  src/cam/frame_convert.cpp
  src/cam/libcamera_backend.cpp
  src/cam/v4l2_backend.cpp
  src/store/media_store.cpp
  src/net/http_server.cpp
  src/ui/ui.cpp
  src/ui/fbdev.cpp
  src/ui/input_evdev.cpp
  src/ui/input_touch.cpp
)

add_executable(qcamera ${SRC})

target_include_directories(qcamera PRIVATE src "${LVGL_INC}")
target_compile_definitions(qcamera PRIVATE LV_CONF_PATH="${LV_CONF_PATH}")
target_link_libraries(qcamera PRIVATE ${LIBJPEG_LIBRARIES})
target_include_directories(qcamera PRIVATE ${LIBJPEG_INCLUDE_DIRS})
target_link_libraries(qcamera PRIVATE pthread)

if(FREETYPE_FOUND)
  target_compile_definitions(qcamera PRIVATE QC_HAVE_FREETYPE=1)
  target_link_libraries(qcamera PRIVATE ${FREETYPE_LIBRARIES})
  target_include_directories(qcamera PRIVATE ${FREETYPE_INCLUDE_DIRS})
endif()

if(LIBCAMERA_FOUND)
  target_compile_definitions(qcamera PRIVATE QC_HAVE_LIBCAMERA=1)
  target_link_libraries(qcamera PRIVATE ${LIBCAMERA_LIBRARIES})
  target_include_directories(qcamera PRIVATE ${LIBCAMERA_INCLUDE_DIRS})
endif()

if(LVGL_EMBEDDED)
  target_compile_definitions(qcamera PRIVATE LV_CONF_INCLUDE_SIMPLE=1)
  file(GLOB LVGL_SOURCES "${LVGL_SRC}/src/*.c" "${LVGL_SRC}/src/*/*.c" "${LVGL_SRC}/src/*/*/*.c")
  target_sources(qcamera PRIVATE ${LVGL_SOURCES})
  target_include_directories(qcamera PRIVATE "${LVGL_SRC}/src")
endif()

set_target_properties(qcamera PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/build"
)

install(TARGETS qcamera RUNTIME DESTINATION bin)
