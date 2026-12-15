cmake_minimum_required(VERSION 3.21)
project(QuirewiseImage VERSION 0.10.0 LANGUAGES C)

# Image provider. The v0.3 image codecs (decode, JPEG 2000, folder and
# processing helpers) are absorbed into src/v03 and compiled under the
# qwimage_* namespace; no imported legacy archives remain.

option(QUIREWISE_BUILD_SHARED "Build Quirewise libraries as shared libraries" OFF)
if(QUIREWISE_BUILD_SHARED)
    set(QW_LIBRARY_TYPE SHARED)
else()
    set(QW_LIBRARY_TYPE STATIC)
endif()

include(CTest)
include(GNUInstallDirs)

if(NOT TARGET Quirewise::Core)
    if(QUIREWISE_CORE_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_CORE_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-core")
    else()
        find_package(QuirewiseCore CONFIG REQUIRED)
    endif()
endif()
if(NOT TARGET Quirewise::Types)
    if(QUIREWISE_TYPES_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_TYPES_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-types")
    else()
        find_package(QuirewiseTypes CONFIG REQUIRED)
    endif()
endif()
if(NOT TARGET Quirewise::Deflate)
    if(QUIREWISE_DEFLATE_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_DEFLATE_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-deflate")
    else()
        find_package(QuirewiseDeflate CONFIG REQUIRED)
    endif()
endif()
if(NOT TARGET Quirewise::Lzma)
    if(QUIREWISE_LZMA_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_LZMA_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-lzma")
    else()
        find_package(QuirewiseLzma CONFIG REQUIRED)
    endif()
endif()
# TIFF/CALS Group 3/4 strips are decoded by the standalone CCITT package.
if(NOT TARGET Quirewise::Ccitt)
    if(QUIREWISE_CCITT_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_CCITT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-ccitt")
    else()
        find_package(QuirewiseCcitt CONFIG REQUIRED)
    endif()
endif()
# MIFF bzip2 payloads come from the standalone bzip2 package.
if(NOT TARGET Quirewise::Bzip2)
    if(QUIREWISE_BZIP2_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_BZIP2_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-bzip2")
    else()
        find_package(QuirewiseBzip2 CONFIG REQUIRED)
    endif()
endif()
# Page rasters are emitted as PNG by the standalone package.
if(NOT TARGET Quirewise::Png)
    if(QUIREWISE_PNG_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_PNG_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-png")
    else()
        find_package(QuirewisePng CONFIG REQUIRED)
    endif()
endif()

# Baseline JPEG decoding/encoding come from the standalone package.
if(NOT TARGET Quirewise::Jpeg)
    if(QUIREWISE_JPEG_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_JPEG_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-jpeg")
    else()
        find_package(QuirewiseJpeg CONFIG REQUIRED)
    endif()
endif()

# JPEG 2000 decoding comes from the standalone package.
if(NOT TARGET Quirewise::Jp2)
    if(QUIREWISE_JP2_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_JP2_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-jp2")
    else()
        find_package(QuirewiseJp2 CONFIG REQUIRED)
    endif()
endif()

file(GLOB_RECURSE QW_IMAGE_ABSORBED CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/*.c")
# The JPEG XL container probe is provided by jxl_parser.c; the decoder is still
# limited to the header/ANS groundwork, so the probe stays the public surface.

add_library(quirewise_image ${QW_LIBRARY_TYPE}
    src/image_provider.c
    src/image_reader.c
    src/image_pages.c
    ${QW_IMAGE_ABSORBED})
add_library(Quirewise::Image ALIAS quirewise_image)
set_target_properties(quirewise_image PROPERTIES
    EXPORT_NAME Image
    POSITION_INDEPENDENT_CODE ON
    C_STANDARD 11
    C_STANDARD_REQUIRED ON)
target_compile_features(quirewise_image PUBLIC c_std_11)
target_include_directories(quirewise_image
    PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/image/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/image/src/core"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/image/src/formats/image")
target_link_libraries(quirewise_image
    PUBLIC Quirewise::Core
    PUBLIC Quirewise::Types Quirewise::Deflate Quirewise::Lzma
    PUBLIC Quirewise::Ccitt
    PUBLIC Quirewise::Bzip2
    PUBLIC Quirewise::Png
    PUBLIC Quirewise::Jpeg
    PUBLIC Quirewise::Jp2)
if(UNIX)
    target_link_libraries(quirewise_image PRIVATE m)
endif()

if(MSVC)
    target_compile_options(quirewise_image PRIVATE /W4)
else()
    target_compile_options(quirewise_image PRIVATE -Wall -Wextra -Wpedantic
        -Wshadow -Wstrict-prototypes -Wmissing-prototypes)
endif()

if(BUILD_TESTING)
    function(qw_image_test name source)
        add_executable(${name} ${source})
        target_compile_features(${name} PRIVATE c_std_11)
        target_include_directories(${name} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/image/src"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/image/src/core"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/image/src/formats/image")
        target_link_libraries(${name} PRIVATE Quirewise::Image)
        add_test(NAME ${name} COMMAND ${name})
    endfunction()

    qw_image_test(quirewise_image_test tests/image_test.c)
    qw_image_test(quirewise_image_compression_migration_test tests/image_compression_migration_test.c)
    target_compile_definitions(quirewise_image_compression_migration_test PRIVATE
        QUIREWISE_IMAGE_TIFF_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/tiff")
    qw_image_test(quirewise_image_encode_test tests/image_encode_test.c)
    qw_image_test(quirewise_image_format_matrix_test
        tests/image_format_matrix_test.c)
    target_compile_definitions(quirewise_image_format_matrix_test PRIVATE
        QUIREWISE_IMAGE_FORMAT_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats")
    qw_image_test(quirewise_image_fuzz_smoke tests/image_fuzz_smoke.c)
    qw_image_test(quirewise_image_malformed_test tests/image_malformed_test.c)
    qw_image_test(quirewise_image_jp2_profile_matrix_test tests/jp2_profile_matrix_test.c)
    if(QUIREWISE_JP2_SOURCE_DIR)
        set(_qw_image_jp2_data "${QUIREWISE_JP2_SOURCE_DIR}/tests/data/jp2")
    else()
        set(_qw_image_jp2_data "${CMAKE_CURRENT_SOURCE_DIR}/../quirewise-jp2/tests/data/jp2")
    endif()
    file(TO_CMAKE_PATH "${_qw_image_jp2_data}" _qw_image_jp2_data)
    target_compile_definitions(quirewise_image_jp2_profile_matrix_test PRIVATE
        QUIREWISE_IMAGE_JP2_FIXTURE_DIR="${_qw_image_jp2_data}")
    qw_image_test(quirewise_image_exr_dwa_test tests/exr_dwa_test.c)
    target_compile_definitions(quirewise_image_exr_dwa_test PRIVATE
        QUIREWISE_EXR_DWA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats")
    qw_image_test(quirewise_image_psd_layers_test tests/psd_layers_test.c)
    target_compile_definitions(quirewise_image_psd_layers_test PRIVATE
        QUIREWISE_PSD_LAYERED="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats/psd-layered.psd")
    qw_image_test(quirewise_image_webp_animation_test tests/webp_animation_test.c)
    target_sources(quirewise_image_webp_animation_test PRIVATE
        tests/webp_vp8_recon_test.c tests/webp_vp8_coverage_test.c)
    target_compile_definitions(quirewise_image_webp_animation_test PRIVATE
        QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/webp")
    qw_image_test(quirewise_image_provider_surface_test
        tests/image_provider_surface_test.c)
    target_compile_definitions(quirewise_image_provider_surface_test PRIVATE
        QUIREWISE_IMAGE_PROVIDER_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats")
    qw_image_test(quirewise_image_codec_lifecycle_test
        tests/image_codec_lifecycle_test.c)
    target_compile_definitions(quirewise_image_codec_lifecycle_test PRIVATE
        QUIREWISE_IMAGE_LIFECYCLE_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats")

    add_executable(quirewise_image_jp2_coverage_fuzzer tests/jp2_coverage_fuzzer.c)
    target_compile_features(quirewise_image_jp2_coverage_fuzzer PRIVATE c_std_11)
    target_include_directories(quirewise_image_jp2_coverage_fuzzer PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/image/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/image/src/core"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/image/src/formats/image")
    target_link_libraries(quirewise_image_jp2_coverage_fuzzer PRIVATE Quirewise::Image)
    add_test(NAME quirewise_image_jp2_coverage_fuzzer
        COMMAND quirewise_image_jp2_coverage_fuzzer --runs 16
                "${_qw_image_jp2_data}/gray53_13x17.jp2")
endif()
