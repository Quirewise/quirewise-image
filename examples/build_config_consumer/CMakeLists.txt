cmake_minimum_required(VERSION 3.21)
project(QuirewiseImageBuildConfigConsumer LANGUAGES C CXX)

find_package(QuirewiseImage CONFIG REQUIRED)

add_executable(image_build_config_c main.c)
target_compile_features(image_build_config_c PRIVATE c_std_11)
target_link_libraries(image_build_config_c PRIVATE Quirewise::Image)

add_executable(image_build_config_cpp main.cpp)
target_compile_features(image_build_config_cpp PRIVATE cxx_std_17)
target_link_libraries(image_build_config_cpp PRIVATE Quirewise::Image)
