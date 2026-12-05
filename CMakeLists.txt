cmake_minimum_required(VERSION 3.18)
project(DeathReplay CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(DeathReplay SHARED src/main.cpp)
target_include_directories(DeathReplay PRIVATE src)
target_link_libraries(DeathReplay log)

# Build for Android arm64 with the NDK:
# cmake -B build -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK/build/cmake/android.toolchain.cmake \
#       -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-28
# cmake --build build
