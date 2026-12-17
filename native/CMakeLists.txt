cmake_minimum_required(VERSION 3.22.1)
project(framegen LANGUAGES CXX)

add_library(framegen SHARED
    src/jni_bridge.cpp
    src/engine.cpp
    src/gl_core.cpp
    src/motion_estimator.cpp
    src/presenter.cpp
    src/frame_history.cpp
    src/metrics.cpp)

target_compile_features(framegen PRIVATE cxx_std_17)
target_compile_options(framegen PRIVATE -O3 -Wall -Wextra -Wno-unused-parameter)
# Android 15 / dispositivos con páginas de 16 KB
target_link_options(framegen PRIVATE -Wl,-z,max-page-size=16384)
target_link_libraries(framegen android EGL GLESv3 log)
