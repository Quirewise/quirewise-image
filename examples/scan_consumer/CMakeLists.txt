cmake_minimum_required(VERSION 3.21)
project(QuirewiseImageScanConsumer LANGUAGES C CXX)

find_package(QuirewiseImage CONFIG REQUIRED)

add_executable(image_scan_consumer_c main.c)
target_compile_features(image_scan_consumer_c PRIVATE c_std_11)
target_link_libraries(image_scan_consumer_c PRIVATE Quirewise::Image)

add_executable(image_scan_consumer_cpp main.cpp)
target_compile_features(image_scan_consumer_cpp PRIVATE cxx_std_17)
target_link_libraries(image_scan_consumer_cpp PRIVATE Quirewise::Image)
