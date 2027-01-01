cmake_minimum_required(VERSION 3.21)
project(QuirewiseImage VERSION 0.10.0 LANGUAGES C)

# Image provider. Source layout:
#   src/provider   Core provider/registry bridge and read/write verbs
#   src/registry   single source of truth for formats/extensions/magic/targets
#   src/reader     decode dispatch, pixel API and provider reader operations
#   src/writer     public encode API and target dispatch
#   src/sequence   page/frame counting, per-page PNG and animation routing
#   src/adapters   standalone PNG/JPEG/JP2/TIFF/WebP/JXL/HEIF package bridges
#   src/processing private Gray8 scan-correction helpers (not installed)
#   src/formats    in-tree format codecs (pending standalone-package migration)
#   src/core       shared byte/unicode/sort helpers
#   src/internal   private headers and private helper implementations
#
# Every source is listed explicitly in cmake/sources.cmake; no source globbing
# is used. See docs/source-layout.md.

option(QUIREWISE_BUILD_SHARED "Build Quirewise libraries as shared libraries" OFF)
if(QUIREWISE_BUILD_SHARED)
    set(QW_LIBRARY_TYPE SHARED)
else()
    set(QW_LIBRARY_TYPE STATIC)
endif()

# Optional QWIR image dialect target (Quirewise::ImageIr).  OFF by default:
# the default build, install set, exported targets and link interface are
# unchanged.  When ON, a separate quirewise_image_ir library is built and
# installed; it links Quirewise::Ir only (IR stays free of image knowledge).
# IR is resolved from an in-tree checkout when QUIREWISE_IR_SOURCE_DIR is set,
# otherwise from an installed QuirewiseIr package on CMAKE_PREFIX_PATH.
option(QUIREWISE_IMAGE_BUILD_IR_DIALECT
    "Build the optional QWIR image dialect target Quirewise::ImageIr" OFF)
if(QUIREWISE_IMAGE_BUILD_IR_DIALECT)
    set(QW_IMAGE_IR_FIND_DEPENDENCY "find_dependency(QuirewiseIr CONFIG)")
else()
    set(QW_IMAGE_IR_FIND_DEPENDENCY "")
endif()

include(CTest)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(cmake/format-profiles.cmake)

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
# BMP/DIB decoding, icon-embedded DIB support and the historical 24-bit BMP
# writer come from the standalone quirewise-bmp package.
if(QW_IMAGE_PACKAGE_BMP AND NOT TARGET Quirewise::Bmp)
    if(QUIREWISE_BMP_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_BMP_SOURCE_DIR}"
                         "${CMAKE_CURRENT_BINARY_DIR}/quirewise-bmp")
    else()
        find_package(QuirewiseBmp CONFIG REQUIRED)
    endif()
endif()
# ICO/CUR containers, entries and embedded payloads come from quirewise-ico
# (which in turn consumes quirewise-bmp and quirewise-png).
if(QW_IMAGE_PACKAGE_ICO AND NOT TARGET Quirewise::Ico)
    if(QUIREWISE_ICO_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_ICO_SOURCE_DIR}"
                         "${CMAKE_CURRENT_BINARY_DIR}/quirewise-ico")
    else()
        find_package(QuirewiseIco CONFIG REQUIRED)
    endif()
endif()
# GIF format/palette/LZW/frame rules and metadata walks come from
# quirewise-gif; Image keeps the public timeline/scheduling API.
if(QW_IMAGE_PACKAGE_GIF AND NOT TARGET Quirewise::Gif)
    if(QUIREWISE_GIF_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_GIF_SOURCE_DIR}"
                         "${CMAKE_CURRENT_BINARY_DIR}/quirewise-gif")
    else()
        find_package(QuirewiseGif CONFIG REQUIRED)
    endif()
endif()
# Netpbm, QOI and TGA decode/encode come from standalone packages.
if(QW_IMAGE_PACKAGE_PNM AND NOT TARGET Quirewise::Pnm)
    if(QUIREWISE_PNM_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_PNM_SOURCE_DIR}"
                         "${CMAKE_CURRENT_BINARY_DIR}/quirewise-pnm")
    else()
        find_package(QuirewisePnm CONFIG REQUIRED)
    endif()
endif()
if(QW_IMAGE_PACKAGE_QOI AND NOT TARGET Quirewise::Qoi)
    if(QUIREWISE_QOI_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_QOI_SOURCE_DIR}"
                         "${CMAKE_CURRENT_BINARY_DIR}/quirewise-qoi")
    else()
        find_package(QuirewiseQoi CONFIG REQUIRED)
    endif()
endif()
if(QW_IMAGE_PACKAGE_TGA AND NOT TARGET Quirewise::Tga)
    if(QUIREWISE_TGA_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_TGA_SOURCE_DIR}"
                         "${CMAKE_CURRENT_BINARY_DIR}/quirewise-tga")
    else()
        find_package(QuirewiseTga CONFIG REQUIRED)
    endif()
endif()
if(QW_IMAGE_USE_DEFLATE AND NOT TARGET Quirewise::Deflate)
    if(QUIREWISE_DEFLATE_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_DEFLATE_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-deflate")
    else()
        find_package(QuirewiseDeflate CONFIG REQUIRED)
    endif()
endif()
if(QW_IMAGE_USE_LZMA AND NOT TARGET Quirewise::Lzma)
    if(QUIREWISE_LZMA_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_LZMA_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-lzma")
    else()
        find_package(QuirewiseLzma CONFIG REQUIRED)
    endif()
endif()
# TIFF/CALS Group 3/4 strips are decoded by the standalone CCITT package.
if(QW_IMAGE_USE_CCITT AND NOT TARGET Quirewise::Ccitt)
    if(QUIREWISE_CCITT_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_CCITT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-ccitt")
    else()
        find_package(QuirewiseCcitt CONFIG REQUIRED)
    endif()
endif()
# MIFF bzip2 payloads come from the standalone bzip2 package.
if(QW_IMAGE_USE_BZIP2 AND NOT TARGET Quirewise::Bzip2)
    if(QUIREWISE_BZIP2_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_BZIP2_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-bzip2")
    else()
        find_package(QuirewiseBzip2 CONFIG REQUIRED)
    endif()
endif()
# Page rasters are emitted as PNG by the standalone package.
if(QW_IMAGE_PACKAGE_PNG AND NOT TARGET Quirewise::Png)
    if(QUIREWISE_PNG_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_PNG_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-png")
    else()
        find_package(QuirewisePng CONFIG REQUIRED)
    endif()
endif()

# Baseline JPEG decoding/encoding come from the standalone package.
if(QW_IMAGE_PACKAGE_JPEG AND NOT TARGET Quirewise::Jpeg)
    if(QUIREWISE_JPEG_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_JPEG_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-jpeg")
    else()
        find_package(QuirewiseJpeg CONFIG REQUIRED)
    endif()
endif()

# JPEG 2000 decoding comes from the standalone package.
if(QW_IMAGE_PACKAGE_JP2 AND NOT TARGET Quirewise::Jp2)
    if(QUIREWISE_JP2_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_JP2_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-jp2")
    else()
        find_package(QuirewiseJp2 CONFIG REQUIRED)
    endif()
endif()

# TIFF/BigTIFF decoding, single-page encoding and page metadata come from the
# standalone TIFF package. Image's adapter calls only its public header.
if(QW_IMAGE_PACKAGE_TIFF AND NOT TARGET Quirewise::Tiff)
    if(QUIREWISE_TIFF_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_TIFF_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-tiff")
    else()
        find_package(QuirewiseTiff CONFIG REQUIRED)
    endif()
endif()

# WebP still/animation decoding and lossless encoding come from the standalone
# package; Image keeps only the adapter and the sequence hooks.
if(QW_IMAGE_PACKAGE_WEBP AND NOT TARGET Quirewise::Webp)
    if(QUIREWISE_WEBP_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_WEBP_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-webp")
    else()
        find_package(QuirewiseWebp CONFIG REQUIRED)
    endif()
endif()

# JPEG XL lossless Modular decoding comes from the standalone package.
if(QW_IMAGE_PACKAGE_JXL AND NOT TARGET Quirewise::Jxl)
    if(QUIREWISE_JXL_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_JXL_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-jxl")
    else()
        find_package(QuirewiseJxl CONFIG REQUIRED)
    endif()
endif()

# Generic raw-pixel algorithms come from the standalone Pixel package;
# Image keeps only the pixel adapter (src/image_pixel_adapter.c) and owns
# codec/document policy.
if(NOT TARGET Quirewise::Pixel)
    if(QUIREWISE_PIXEL_SOURCE_DIR)
        set(QUIREWISE_PIXEL_BUILD_EXAMPLES OFF)
        set(QUIREWISE_PIXEL_BUILD_BENCH OFF)
        set(_qw_image_saved_build_testing ${BUILD_TESTING})
        set(BUILD_TESTING OFF)
        add_subdirectory("${QUIREWISE_PIXEL_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-pixel")
        set(BUILD_TESTING ${_qw_image_saved_build_testing})
        unset(QUIREWISE_PIXEL_BUILD_EXAMPLES)
        unset(QUIREWISE_PIXEL_BUILD_BENCH)
    else()
        find_package(QuirewisePixel 1.0 CONFIG REQUIRED)
    endif()
endif()

# Generic pixel transforms use ImgProc unconditionally. The Vision scan
# backend additionally links Vision. Both may be supplied as source trees for
# source-only builds; installed-package builds keep the find_package path.
if(NOT TARGET Quirewise::Imgproc)
    if(QUIREWISE_IMGPROC_SOURCE_DIR)
        set(_qw_image_saved_build_testing ${BUILD_TESTING})
        set(BUILD_TESTING OFF)
        add_subdirectory("${QUIREWISE_IMGPROC_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-imgproc")
        set(BUILD_TESTING ${_qw_image_saved_build_testing})
    else()
        find_package(QuirewiseImgproc 0.1 CONFIG REQUIRED)
    endif()
endif()
if(QW_IMAGE_SCAN_BACKEND_EFFECTIVE STREQUAL "Vision" AND NOT TARGET Quirewise::Vision)
    if(QUIREWISE_VISION_SOURCE_DIR)
        set(_qw_image_saved_build_testing ${BUILD_TESTING})
        set(BUILD_TESTING OFF)
        add_subdirectory("${QUIREWISE_VISION_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-vision")
        set(BUILD_TESTING ${_qw_image_saved_build_testing})
    else()
        find_package(QuirewiseVision 0.1 CONFIG REQUIRED)
    endif()
endif()

# HEIF container plus AVIF (AV1) and HEIC (HEVC) codecs come from the
# standalone quirewise-heif package and its installed dependencies
# (QuirewiseAv1 and quirewise-hevc). The package is always consumed as an
# installed CMake package: build/install quirewise-av1, quirewise-hevc and
# quirewise-heif first and make all three prefixes reachable through
# CMAKE_PREFIX_PATH. Image links Quirewise::Heif in shared builds and
# Quirewise::HeifStatic in static builds.
if(QW_IMAGE_PACKAGE_HEIF)
    find_package(QuirewiseHeif 0.1 CONFIG REQUIRED)
endif()

include(cmake/sources.cmake)

add_library(quirewise_image ${QW_LIBRARY_TYPE} ${QW_IMAGE_SOURCES})
add_library(Quirewise::Image ALIAS quirewise_image)
target_compile_definitions(quirewise_image PRIVATE
    ${QW_IMAGE_FORMAT_DEFINITIONS})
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
        ${QW_IMAGE_PRIVATE_INCLUDE_DIRS})
# Every shipped public dependency is declared as a literal
# target_link_libraries entry on the package target (no list variable), so
# static dependency audits see exactly the same direct edge set that CMake
# links.  The shared Image DLL links the installed shared dependency
# packages; a consumer linking only Quirewise::Image still resolves the
# public provider API through the transitively propagated import libraries.
target_link_libraries(quirewise_image PUBLIC Quirewise::Core Quirewise::Types)
if(QW_IMAGE_PACKAGE_BMP)
    target_link_libraries(quirewise_image PUBLIC Quirewise::Bmp)
endif()
if(QW_IMAGE_PACKAGE_ICO)
    target_link_libraries(quirewise_image PUBLIC Quirewise::Ico)
endif()
if(QW_IMAGE_PACKAGE_PNM)
    target_link_libraries(quirewise_image PUBLIC Quirewise::Pnm)
endif()
if(QW_IMAGE_PACKAGE_QOI)
    target_link_libraries(quirewise_image PUBLIC Quirewise::Qoi)
endif()
if(QW_IMAGE_PACKAGE_TGA)
    target_link_libraries(quirewise_image PUBLIC Quirewise::Tga)
endif()
if(QW_IMAGE_PACKAGE_GIF)
    target_link_libraries(quirewise_image PUBLIC Quirewise::Gif)
endif()
if(QW_IMAGE_USE_DEFLATE)
    target_link_libraries(quirewise_image PUBLIC Quirewise::Deflate)
endif()
if(QW_IMAGE_USE_LZMA)
    target_link_libraries(quirewise_image PUBLIC Quirewise::Lzma)
endif()
if(QW_IMAGE_USE_CCITT)
    target_link_libraries(quirewise_image PUBLIC Quirewise::Ccitt)
endif()
if(QW_IMAGE_USE_BZIP2)
    target_link_libraries(quirewise_image PUBLIC Quirewise::Bzip2)
endif()
if(QW_IMAGE_PACKAGE_PNG)
    target_link_libraries(quirewise_image PUBLIC Quirewise::Png)
endif()
if(QW_IMAGE_PACKAGE_JPEG)
    target_link_libraries(quirewise_image PUBLIC Quirewise::Jpeg)
endif()
if(QW_IMAGE_PACKAGE_JP2)
    target_link_libraries(quirewise_image PUBLIC Quirewise::Jp2)
endif()
if(QW_IMAGE_PACKAGE_TIFF)
    target_link_libraries(quirewise_image PUBLIC Quirewise::Tiff)
endif()
if(QW_IMAGE_PACKAGE_WEBP)
    target_link_libraries(quirewise_image PUBLIC Quirewise::Webp)
endif()
if(QW_IMAGE_PACKAGE_JXL)
    target_link_libraries(quirewise_image PUBLIC Quirewise::Jxl)
endif()
if(QW_IMAGE_PACKAGE_HEIF)
    if(QUIREWISE_BUILD_SHARED)
        target_link_libraries(quirewise_image PUBLIC Quirewise::Heif)
    else()
        target_link_libraries(quirewise_image PUBLIC Quirewise::HeifStatic)
    endif()
endif()
target_link_libraries(quirewise_image PRIVATE Quirewise::Pixel)
if(UNIX)
    target_link_libraries(quirewise_image PRIVATE m)
endif()
target_link_libraries(quirewise_image PRIVATE Quirewise::Imgproc)
if(QW_IMAGE_SCAN_BACKEND_EFFECTIVE STREQUAL "Vision")
    target_link_libraries(quirewise_image PRIVATE Quirewise::Vision)
endif()

if(MSVC)
    target_compile_options(quirewise_image PRIVATE /W4)
else()
    target_compile_options(quirewise_image PRIVATE -Wall -Wextra -Wpedantic
        -Wshadow -Wstrict-prototypes -Wmissing-prototypes)
endif()

if(QUIREWISE_BUILD_SHARED AND WIN32)
    set_target_properties(quirewise_image PROPERTIES
        WINDOWS_EXPORT_ALL_SYMBOLS ON)
endif()

if(QUIREWISE_BUILD_SHARED AND (MINGW OR UNIX))
    # The shared Image bundles the static packages and exposes their symbols
    # (the provider read path shares Core's registry).  Core and Types have no
    # symbol-level references from Image for every entry used by consumers, so
    # include both archives whole and re-export them with the DLL.
    target_link_options(quirewise_image PRIVATE
        "-Wl,--whole-archive" "$<TARGET_FILE:Quirewise::Core>" "-Wl,--no-whole-archive"
        "-Wl,--whole-archive" "$<TARGET_FILE:Quirewise::Types>" "-Wl,--no-whole-archive")
endif()

# ---------------------------------------------------------------------------
# Optional QWIR image dialect (Quirewise::ImageIr), OFF by default.
# ---------------------------------------------------------------------------
if(QUIREWISE_IMAGE_BUILD_IR_DIALECT)
    if(NOT TARGET Quirewise::Ir)
        if(QUIREWISE_IR_SOURCE_DIR)
            add_subdirectory("${QUIREWISE_IR_SOURCE_DIR}"
                "${CMAKE_CURRENT_BINARY_DIR}/quirewise-ir")
        else()
            find_package(QuirewiseIr CONFIG REQUIRED)
        endif()
    endif()

    add_library(quirewise_image_ir ${QW_LIBRARY_TYPE} src/ir/image_ir.c)
    add_library(Quirewise::ImageIr ALIAS quirewise_image_ir)
    set_target_properties(quirewise_image_ir PROPERTIES
        EXPORT_NAME ImageIr
        OUTPUT_NAME quirewise_image_ir
        POSITION_INDEPENDENT_CODE ON
        C_STANDARD 11
        C_STANDARD_REQUIRED ON)
    target_compile_features(quirewise_image_ir PUBLIC c_std_11)
    target_include_directories(quirewise_image_ir
        PUBLIC
            "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
            "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
    target_link_libraries(quirewise_image_ir PUBLIC Quirewise::Ir)
    if(QUIREWISE_BUILD_SHARED)
        target_compile_definitions(quirewise_image_ir
            PRIVATE QUIREWISE_IMAGE_IR_EXPORTS
            PUBLIC QUIREWISE_IMAGE_IR_SHARED)
        if(WIN32)
            set_target_properties(quirewise_image_ir PROPERTIES
                WINDOWS_EXPORT_ALL_SYMBOLS ON)
        else()
            set_target_properties(quirewise_image_ir PROPERTIES
                C_VISIBILITY_PRESET hidden
                VISIBILITY_INLINES_HIDDEN ON)
        endif()
    endif()
    if(MSVC)
        target_compile_options(quirewise_image_ir PRIVATE /W4)
    else()
        target_compile_options(quirewise_image_ir PRIVATE -Wall -Wextra -Wpedantic
            -Wshadow -Wstrict-prototypes -Wmissing-prototypes)
    endif()
endif()

# Install/export surface for an installed-header consumer. Public headers are
# include/quirewise/image/image.h and pixels.h (plus image_ir.h only when the
# optional dialect target is built); headers and sources under src/ are private
# and are never installed.
set(QW_IMAGE_INSTALL_TARGETS quirewise_image)
if(QUIREWISE_IMAGE_BUILD_IR_DIALECT)
    list(APPEND QW_IMAGE_INSTALL_TARGETS quirewise_image_ir)
endif()
install(TARGETS ${QW_IMAGE_INSTALL_TARGETS} EXPORT QuirewiseImageTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(FILES include/quirewise/image/image.h include/quirewise/image/pixels.h
    include/quirewise/image/build.h include/quirewise/image/adapter.h
    include/quirewise/image/transform.h include/quirewise/image/edit.h
    include/quirewise/image/precision.h include/quirewise/image/metadata.h
    include/quirewise/image/apng_write.h
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/quirewise/image")
if(QW_IMAGE_SCAN_BACKEND_EFFECTIVE STREQUAL "Vision")
    install(FILES include/quirewise/image/scan.h
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/quirewise/image")
endif()
if(QUIREWISE_IMAGE_BUILD_IR_DIALECT)
    install(FILES include/quirewise/image/image_ir.h
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/quirewise/image")
endif()
install(FILES README.md LICENSE
    DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/doc/quirewise-image")
install(DIRECTORY docs/
    DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/doc/quirewise-image/docs")
install(EXPORT QuirewiseImageTargets
    FILE QuirewiseImageTargets.cmake
    NAMESPACE Quirewise::
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseImage")

set(QW_IMAGE_FIND_DEPENDENCIES
    "find_dependency(QuirewiseCore CONFIG)\nfind_dependency(QuirewiseTypes CONFIG)\n")
if(QW_IMAGE_PACKAGE_BMP)
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewiseBmp CONFIG)\n")
endif()
if(QW_IMAGE_PACKAGE_ICO)
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewiseIco CONFIG)\n")
endif()
if(QW_IMAGE_PACKAGE_PNM)
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewisePnm CONFIG)\n")
endif()
if(QW_IMAGE_PACKAGE_QOI)
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewiseQoi CONFIG)\n")
endif()
if(QW_IMAGE_PACKAGE_TGA)
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewiseTga CONFIG)\n")
endif()
if(QW_IMAGE_PACKAGE_GIF)
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewiseGif CONFIG)\n")
endif()
if(QW_IMAGE_USE_DEFLATE)
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewiseDeflate CONFIG)\n")
endif()
if(QW_IMAGE_USE_LZMA)
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewiseLzma CONFIG)\n")
endif()
if(QW_IMAGE_USE_CCITT)
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewiseCcitt CONFIG)\n")
endif()
if(QW_IMAGE_USE_BZIP2)
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewiseBzip2 CONFIG)\n")
endif()
if(QW_IMAGE_PACKAGE_PNG)
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewisePng CONFIG)\n")
endif()
if(QW_IMAGE_PACKAGE_JPEG)
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewiseJpeg CONFIG)\n")
endif()
if(QW_IMAGE_PACKAGE_JP2)
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewiseJp2 CONFIG)\n")
endif()
if(QW_IMAGE_PACKAGE_TIFF)
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewiseTiff CONFIG)\n")
endif()
if(QW_IMAGE_PACKAGE_WEBP)
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewiseWebp CONFIG)\n")
endif()
if(QW_IMAGE_PACKAGE_JXL)
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewiseJxl CONFIG)\n")
endif()
string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewisePixel 1.0 CONFIG)\n")
string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewiseImgproc 0.1 CONFIG)\n")
if(QW_IMAGE_PACKAGE_HEIF)
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewiseHeif 0.1 CONFIG)\n")
endif()
if(QW_IMAGE_SCAN_BACKEND_EFFECTIVE STREQUAL "Vision")
    string(APPEND QW_IMAGE_FIND_DEPENDENCIES "find_dependency(QuirewiseVision 0.1 CONFIG)\n")
endif()

function(_qw_image_manifest_list out_list out_var)
    set(_qw_text "")
    foreach(_qw_item IN LISTS ${out_list})
        if(NOT _qw_text STREQUAL "")
            string(APPEND _qw_text ", ")
        endif()
        string(APPEND _qw_text "\"${_qw_item}\"")
    endforeach()
    set(${out_var} "${_qw_text}" PARENT_SCOPE)
endfunction()

set(_qw_manifest_packages Core Types)
if(QW_IMAGE_PACKAGE_BMP)
    list(APPEND _qw_manifest_packages Bmp)
endif()
if(QW_IMAGE_PACKAGE_ICO)
    list(APPEND _qw_manifest_packages Ico)
endif()
if(QW_IMAGE_PACKAGE_PNM)
    list(APPEND _qw_manifest_packages Pnm)
endif()
if(QW_IMAGE_PACKAGE_QOI)
    list(APPEND _qw_manifest_packages Qoi)
endif()
if(QW_IMAGE_PACKAGE_TGA)
    list(APPEND _qw_manifest_packages Tga)
endif()
if(QW_IMAGE_PACKAGE_GIF)
    list(APPEND _qw_manifest_packages Gif)
endif()
if(QW_IMAGE_USE_DEFLATE)
    list(APPEND _qw_manifest_packages Deflate)
endif()
if(QW_IMAGE_USE_LZMA)
    list(APPEND _qw_manifest_packages Lzma)
endif()
if(QW_IMAGE_USE_CCITT)
    list(APPEND _qw_manifest_packages Ccitt)
endif()
if(QW_IMAGE_USE_BZIP2)
    list(APPEND _qw_manifest_packages Bzip2)
endif()
if(QW_IMAGE_PACKAGE_PNG)
    list(APPEND _qw_manifest_packages Png)
endif()
if(QW_IMAGE_PACKAGE_JPEG)
    list(APPEND _qw_manifest_packages Jpeg)
endif()
if(QW_IMAGE_PACKAGE_JP2)
    list(APPEND _qw_manifest_packages Jp2)
endif()
if(QW_IMAGE_PACKAGE_TIFF)
    list(APPEND _qw_manifest_packages Tiff)
endif()
if(QW_IMAGE_PACKAGE_WEBP)
    list(APPEND _qw_manifest_packages Webp)
endif()
if(QW_IMAGE_PACKAGE_JXL)
    list(APPEND _qw_manifest_packages Jxl)
endif()
if(QW_IMAGE_PACKAGE_HEIF)
    list(APPEND _qw_manifest_packages Heif)
endif()
list(APPEND _qw_manifest_packages Pixel)
list(APPEND _qw_manifest_packages Imgproc Geometry Color)
if(QW_IMAGE_SCAN_BACKEND_EFFECTIVE STREQUAL "Vision")
    list(APPEND _qw_manifest_packages Vision)
endif()
set(_qw_manifest_format_list "")
foreach(_qw_fmt IN LISTS QW_IMAGE_ALL_FORMATS)
    list(FIND QW_IMAGE_ENABLED_FORMATS "${_qw_fmt}" _qw_manifest_idx)
    if(NOT _qw_manifest_idx EQUAL -1)
        list(APPEND _qw_manifest_format_list "${_qw_fmt}")
    endif()
endforeach()
_qw_image_manifest_list(_qw_manifest_format_list QW_IMAGE_MANIFEST_FORMATS)
_qw_image_manifest_list(QW_IMAGE_ENABLED_TARGETS QW_IMAGE_MANIFEST_TARGETS)
_qw_image_manifest_list(_qw_manifest_packages QW_IMAGE_MANIFEST_PACKAGES)
set(_qw_manifest_direct ${_qw_manifest_packages})
list(REMOVE_ITEM _qw_manifest_direct Core Types Pixel)
_qw_image_manifest_list(_qw_manifest_direct QW_IMAGE_MANIFEST_DIRECT_DEPS)
if(QUIREWISE_IMAGE_BUILD_IR_DIALECT)
    set(_qw_manifest_ir 1)
else()
    set(_qw_manifest_ir 0)
endif()
# Scan helpers: the retired M7 legacy helpers are no longer built (see
# cmake/format-profiles.cmake); only the public Vision scan session remains.
set(_qw_manifest_scan 0)
set(_qw_manifest_scan_backend "${QW_IMAGE_SCAN_BACKEND_EFFECTIVE}")
configure_file(
    cmake/image-build-manifest.json.in
    "${CMAKE_CURRENT_BINARY_DIR}/image-build-manifest.json" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/image-build-manifest.json"
    DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/doc/quirewise-image")

configure_package_config_file(
    cmake/QuirewiseImageConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseImageConfig.cmake"
    INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseImage")
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseImageConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMajorVersion)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseImageConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseImageConfigVersion.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseImage")

if(BUILD_TESTING AND QW_IMAGE_BUILD_FULL)
    # Test-only dependency access.  A shared Image exposes only its own
    # headers through the installed interface (the dependency packages are
    # bundled or linked privately), while the in-tree tests exercise the
    # dependency public headers and the package bridge functions directly.
    # Compile and link the tests against the same dependency targets the
    # library uses; the installed consumer interface is unaffected.
    set(QW_IMAGE_TEST_DEP_TARGETS
        Quirewise::Core Quirewise::Types Quirewise::Deflate Quirewise::Lzma
        Quirewise::Ccitt Quirewise::Bzip2 Quirewise::Png Quirewise::Jpeg
        Quirewise::Jp2 Quirewise::Tiff Quirewise::Webp Quirewise::Jxl
        Quirewise::Pixel)
    if(QUIREWISE_BUILD_SHARED)
        list(APPEND QW_IMAGE_TEST_DEP_TARGETS Quirewise::Heif)
    else()
        list(APPEND QW_IMAGE_TEST_DEP_TARGETS Quirewise::HeifStatic)
    endif()
    set(QW_IMAGE_TEST_DEP_INCLUDES "")
    foreach(_qw_dep IN LISTS QW_IMAGE_TEST_DEP_TARGETS)
        get_target_property(_qw_incs ${_qw_dep} INTERFACE_INCLUDE_DIRECTORIES)
        if(_qw_incs)
            foreach(_qw_inc IN LISTS _qw_incs)
                string(REGEX REPLACE "^\\$<BUILD_INTERFACE:(.*)>$" "\\1"
                    _qw_inc "${_qw_inc}")
                string(REGEX REPLACE "^\\$<INSTALL_INTERFACE:(.*)>$" "\\1"
                    _qw_inc "${_qw_inc}")
                list(APPEND QW_IMAGE_TEST_DEP_INCLUDES "${_qw_inc}")
            endforeach()
        endif()
    endforeach()
    list(REMOVE_DUPLICATES QW_IMAGE_TEST_DEP_INCLUDES)

    function(qw_image_test name source)
        add_executable(${name} ${source})
        target_compile_features(${name} PRIVATE c_std_11)
        target_include_directories(${name} PRIVATE
            ${QW_IMAGE_PRIVATE_INCLUDE_DIRS} ${QW_IMAGE_TEST_DEP_INCLUDES})
        target_link_libraries(${name} PRIVATE Quirewise::Image
            ${QW_IMAGE_TEST_DEP_TARGETS})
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
    qw_image_test(quirewise_image_xwd_codec_test
        tests/image_xwd_codec_test.c)
    target_compile_definitions(quirewise_image_xwd_codec_test PRIVATE
        QUIREWISE_IMAGE_XWD_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats")
    qw_image_test(quirewise_image_fuzz_smoke tests/image_fuzz_smoke.c)
    qw_image_test(quirewise_image_malformed_test tests/image_malformed_test.c)
    qw_image_test(quirewise_image_jp2_profile_matrix_test tests/jp2_profile_matrix_test.c)
    if(QUIREWISE_JP2_SOURCE_DIR)
        set(_qw_image_jp2_data "${QUIREWISE_JP2_SOURCE_DIR}/tests/data/jp2")
    else()
        # The JP2 fixtures used by the Image tests are carried in the Image
        # tree; a source-only build does not depend on a sibling
        # quirewise-jp2 checkout.
        set(_qw_image_jp2_data "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/jp2")
    endif()
    file(TO_CMAKE_PATH "${_qw_image_jp2_data}" _qw_image_jp2_data)
    target_compile_definitions(quirewise_image_jp2_profile_matrix_test PRIVATE
        QUIREWISE_IMAGE_JP2_FIXTURE_DIR="${_qw_image_jp2_data}")
    qw_image_test(quirewise_image_exr_dwa_test tests/exr_dwa_test.c)
    target_compile_definitions(quirewise_image_exr_dwa_test PRIVATE
        QUIREWISE_EXR_DWA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats")
    qw_image_test(quirewise_image_psd_layers_test tests/psd_layers_test.c)
    target_compile_definitions(quirewise_image_psd_layers_test PRIVATE
        QUIREWISE_PSD_LAYERED="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats/psd-layered.psd"
        QUIREWISE_PSB_LAYERED="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats/psb_zip_24x16.psb"
        QUIREWISE_PSD_BITMAP="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats/psd_bitmap_24x16.psd")
    qw_image_test(quirewise_image_webp_animation_test tests/webp_animation_test.c)
    target_compile_definitions(quirewise_image_webp_animation_test PRIVATE
        QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/webp")
    qw_image_test(quirewise_image_webp_jxl_adapter_test
        tests/image_webp_jxl_adapter_test.c)
    target_compile_definitions(quirewise_image_webp_jxl_adapter_test PRIVATE
        QUIREWISE_IMAGE_ADAPTER_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats"
        QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/webp")
    qw_image_test(quirewise_image_provider_surface_test
        tests/image_provider_surface_test.c)
    target_compile_definitions(quirewise_image_provider_surface_test PRIVATE
        QUIREWISE_IMAGE_PROVIDER_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats")
    qw_image_test(quirewise_image_codec_lifecycle_test
        tests/image_codec_lifecycle_test.c)
    target_compile_definitions(quirewise_image_codec_lifecycle_test PRIVATE
        QUIREWISE_IMAGE_LIFECYCLE_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats")
    qw_image_test(quirewise_image_public_api_test
        tests/image_public_api_test.c)
    target_compile_definitions(quirewise_image_public_api_test PRIVATE
        QUIREWISE_IMAGE_PIXELS_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats"
        QUIREWISE_IMAGE_JP2_FIXTURE_DIR="${_qw_image_jp2_data}")
qw_image_test(quirewise_image_browse_test
tests/image_browse_test.c)
qw_image_test(quirewise_image_transform_test tests/image_transform_test.c)
qw_image_test(quirewise_image_edit_test tests/image_edit_test.c)
qw_image_test(quirewise_image_edit_angle_test tests/image_edit_angle_test.c)
qw_image_test(quirewise_image_stream_test tests/image_stream_test.c)
target_compile_definitions(quirewise_image_stream_test PRIVATE
    QUIREWISE_IMAGE_STREAM_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats")
qw_image_test(quirewise_image_stream_formats_test tests/image_stream_formats_test.c)
target_compile_definitions(quirewise_image_stream_formats_test PRIVATE
    QUIREWISE_IMAGE_STREAM_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats")
qw_image_test(quirewise_image_precision_test tests/image_precision_test.c)
target_compile_definitions(quirewise_image_precision_test PRIVATE
    QUIREWISE_IMAGE_PRECISION_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/precision")
    target_compile_definitions(quirewise_image_browse_test PRIVATE
        QUIREWISE_IMAGE_BROWSE_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats"
        QUIREWISE_IMAGE_BROWSE_WEBP_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/webp")
    qw_image_test(quirewise_image_region_test
        tests/image_region_test.c)
    target_compile_definitions(quirewise_image_region_test PRIVATE
        QUIREWISE_IMAGE_REGION_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats"
        QUIREWISE_IMAGE_REGION_WEBP_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/webp")
    qw_image_test(quirewise_image_png_unification_test
        tests/image_png_unification_test.c)
    target_compile_definitions(quirewise_image_png_unification_test PRIVATE
        QUIREWISE_IMAGE_PNG_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats")
    qw_image_test(quirewise_image_registry_test
        tests/image_registry_test.c)
    target_compile_definitions(quirewise_image_registry_test PRIVATE
        QUIREWISE_IMAGE_REGISTRY_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats"
        QUIREWISE_IMAGE_REGISTRY_WEBP_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/webp"
        QUIREWISE_IMAGE_JP2_FIXTURE_DIR="${_qw_image_jp2_data}")
    qw_image_test(quirewise_image_tiff_adapter_test
        tests/image_tiff_adapter_test.c)
    target_compile_definitions(quirewise_image_tiff_adapter_test PRIVATE
        QUIREWISE_IMAGE_TIFF_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats")
    if(QW_IMAGE_SCAN_BACKEND_EFFECTIVE STREQUAL "Vision")
        qw_image_test(quirewise_image_scan_test tests/image_scan_test.c)
        target_compile_definitions(quirewise_image_scan_test PRIVATE
            QUIREWISE_IMAGE_SCAN_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats")
    endif()
    qw_image_test(quirewise_image_pixel_adapter_test
        tests/image_pixel_adapter_test.c)
    qw_image_test(quirewise_image_apng_compose_test
        tests/image_apng_compose_test.c)
    target_compile_definitions(quirewise_image_apng_compose_test PRIVATE
        QUIREWISE_IMAGE_FRAME_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats")
    qw_image_test(quirewise_image_webp_animation_provider_test
        tests/image_webp_animation_provider_test.c)
    target_compile_definitions(quirewise_image_webp_animation_provider_test PRIVATE
        QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/webp")
    qw_image_test(quirewise_image_webp_cancel_test
        tests/image_webp_cancel_test.c)
    target_compile_definitions(quirewise_image_webp_cancel_test PRIVATE
        QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/webp")
    qw_image_test(quirewise_image_long_anim_test
        tests/image_long_anim_test.c)
    target_compile_definitions(quirewise_image_long_anim_test PRIVATE
        QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/webp")
    qw_image_test(quirewise_image_frame_index_test
        tests/image_frame_index_test.c)
    target_compile_definitions(quirewise_image_frame_index_test PRIVATE
        QUIREWISE_IMAGE_FRAME_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats")
    qw_image_test(quirewise_image_gif_compose_test
        tests/image_gif_compose_test.c)
    target_compile_definitions(quirewise_image_gif_compose_test PRIVATE
        QUIREWISE_IMAGE_GIF_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats"
        QUIREWISE_IMAGE_WEBP_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/webp")

    qw_image_test(quirewise_image_heif_integration_test
        tests/image_heif_integration_test.c)
    target_compile_definitions(quirewise_image_heif_integration_test PRIVATE
        QUIREWISE_IMAGE_HEIF_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/heif"
        QUIREWISE_IMAGE_HEIF_FORMAT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats")

    qw_image_test(quirewise_image_adapter_contract_test
        tests/image_adapter_contract_test.c)

    if(QUIREWISE_IMAGE_BUILD_IR_DIALECT)
        add_executable(quirewise_image_ir_test tests/image_ir_test.c)
        target_compile_features(quirewise_image_ir_test PRIVATE c_std_11)
        target_link_libraries(quirewise_image_ir_test PRIVATE Quirewise::ImageIr Quirewise::Ir)
        add_test(NAME quirewise_image_ir_test COMMAND quirewise_image_ir_test)
    endif()

    add_executable(quirewise_image_jp2_coverage_fuzzer tests/jp2_coverage_fuzzer.c)
    target_compile_features(quirewise_image_jp2_coverage_fuzzer PRIVATE c_std_11)
    target_include_directories(quirewise_image_jp2_coverage_fuzzer PRIVATE
        ${QW_IMAGE_PRIVATE_INCLUDE_DIRS} ${QW_IMAGE_TEST_DEP_INCLUDES})
    target_link_libraries(quirewise_image_jp2_coverage_fuzzer PRIVATE
        Quirewise::Image ${QW_IMAGE_TEST_DEP_TARGETS})
    add_test(NAME quirewise_image_jp2_coverage_fuzzer
        COMMAND quirewise_image_jp2_coverage_fuzzer --runs 16
                "${_qw_image_jp2_data}/gray53_13x17.jp2")
endif()

# M8-A2 configuration capability test: built for every profile, including
# Minimal/Custom where the historical full-corpus tests above are not built.
if(BUILD_TESTING)
    string(REPLACE ";" "," _qw_image_expected_formats
        "${QW_IMAGE_ENABLED_FORMATS}")
    add_executable(quirewise_image_build_config_test
        tests/image_build_config_test.c)
    target_compile_features(quirewise_image_build_config_test PRIVATE c_std_11)
    target_include_directories(quirewise_image_build_config_test PRIVATE
        ${QW_IMAGE_PRIVATE_INCLUDE_DIRS})
    target_link_libraries(quirewise_image_build_config_test
        PRIVATE Quirewise::Image)
    target_compile_definitions(quirewise_image_build_config_test PRIVATE
        QWIMAGE_CONFIG_EXPECTED_PROFILE="${_qw_profile_name}"
        QWIMAGE_CONFIG_EXPECTED_FORMATS="${_qw_image_expected_formats}"
        QWIMAGE_CONFIG_EXPECTED_SCAN_BACKEND="${QW_IMAGE_SCAN_BACKEND_EFFECTIVE}"
        QWIMAGE_CONFIG_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/formats")
    if(QW_IMAGE_SCAN_BACKEND_EFFECTIVE STREQUAL "Vision")
        target_compile_definitions(quirewise_image_build_config_test PRIVATE
            QWIMAGE_CONFIG_SCAN_API=1)
    else()
        target_compile_definitions(quirewise_image_build_config_test PRIVATE
            QWIMAGE_CONFIG_SCAN_API=0)
    endif()
    add_test(NAME quirewise_image_build_config_test
        COMMAND quirewise_image_build_config_test)
endif()
