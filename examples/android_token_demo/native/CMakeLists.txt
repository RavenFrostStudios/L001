# L001 - Created by RavenFrostStudios.
cmake_minimum_required(VERSION 3.22.1)
project(l001_token_demo LANGUAGES C)

add_library(l001_token_demo SHARED bridge.c jni.c)
target_include_directories(l001_token_demo PRIVATE "${L001_MODEL_INPUT}/generated")
set_target_properties(l001_token_demo PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES
    C_EXTENSIONS NO C_VISIBILITY_PRESET hidden)
target_compile_options(l001_token_demo PRIVATE -fno-fast-math -fno-unsafe-math-optimizations
    -ffp-contract=off)
target_link_options(l001_token_demo PRIVATE "-Wl,-z,max-page-size=16384")
target_link_libraries(l001_token_demo PRIVATE m)
