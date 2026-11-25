# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.

cmake_minimum_required(VERSION 3.20)
project(l001 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_executable(l001c compiler/main.cpp compiler/checker.cpp compiler/source.cpp compiler/lexer.cpp compiler/parser.cpp compiler/formatter.cpp compiler/semantic.cpp compiler/metadata.cpp compiler/inspect.cpp compiler/edit.cpp compiler/invalidation.cpp compiler/scalar.cpp compiler/mir.cpp compiler/mir_lower.cpp compiler/mir_verify.cpp compiler/manifest.cpp)
if(MSVC)
    target_compile_options(l001c PRIVATE /W4 /utf-8)
    target_link_options(l001c PRIVATE /STACK:8388608)
    target_sources(l001c PRIVATE compiler/windows-utf8.manifest)
else()
    target_compile_options(l001c PRIVATE -Wall -Wextra -Wpedantic)
endif()
