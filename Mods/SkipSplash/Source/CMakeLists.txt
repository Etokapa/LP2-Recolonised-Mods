cmake_minimum_required(VERSION 3.20)
project(SkipSplash LANGUAGES CXX)
add_library(SkipSplash SHARED skip_splash.cpp)
target_compile_features(SkipSplash PRIVATE cxx_std_17)
