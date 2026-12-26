cmake_minimum_required(VERSION 3.22.1)
project("nyalip3d")

add_library(native_app_glue STATIC
    ${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c
)
target_include_directories(native_app_glue PUBLIC
    ${ANDROID_NDK}/sources/android/native_app_glue
)

set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -u ANativeActivity_onCreate")

add_library(nyalip3d SHARED main.cpp)

target_include_directories(nyalip3d PRIVATE
    ${ANDROID_NDK}/sources/android/native_app_glue
)

target_link_libraries(nyalip3d
    native_app_glue
    android
    aaudio
    EGL
    GLESv3
    log
    m
)
