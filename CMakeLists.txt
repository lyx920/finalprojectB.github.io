cmake_minimum_required(VERSION 3.16)
project(FinalB LANGUAGES CXX)

add_executable(FinalB main.cpp)
target_compile_features(FinalB PRIVATE cxx_std_17)

if(MSVC)
    target_compile_options(FinalB PRIVATE /W4 /utf-8)
else()
    target_compile_options(FinalB PRIVATE -Wall -Wextra -Wpedantic)
endif()
