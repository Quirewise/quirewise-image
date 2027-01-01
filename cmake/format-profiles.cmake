# Format profiles and per-format switches for Quirewise::Image (M8-A2).
# Included by CMakeLists.txt before packages/sources are resolved.

set(QW_IMAGE_ALL_FORMATS
    png jpg bmp tiff gif webp jp2 psd tga qoi ppm hdr sgi pcx dcm ico dds pfm
    ras wbmp xbm xpm pam pnm cur mng psb miff exr jng fits cal vicar dpx avs
    mtv dib palm xwd sixel imtxt viff otb mat ff dcx apng aai wpg xv cin ipl
    pgx pdb vips sf3 art pict fl32 avif heic jxl)

set(QW_IMAGE_ALL_TARGETS
    png bmp tiff jpg webp tga qoi ppm gif hdr sgi pcx pam mtv avs dds ff aai
    ras miff avif heic)

set(QW_IMAGE_BASIC_FORMATS png jpg bmp gif)

set(QW_IMAGE_STANDARD_FORMATS
    ${QW_IMAGE_BASIC_FORMATS}
    tiff webp apng mng jng ico cur jp2 jxl avif heic psd psb tga qoi ppm pnm
    pam dds hdr xbm xpm wbmp dib ff)

set(QW_IMAGE_PROFESSIONAL_FORMATS
    ${QW_IMAGE_STANDARD_FORMATS}
    exr pfm dcm fits vicar dpx sgi pcx miff ras cal cin dcx viff otb mat wpg
    palm pdb xv ipl pgx vips)

set(QW_IMAGE_FULL_FORMATS
    ${QW_IMAGE_PROFESSIONAL_FORMATS}
    sf3 art pict fl32 aai avs mtv xwd sixel imtxt)

set(QUIREWISE_IMAGE_PROFILE "Full" CACHE STRING
    "Image format profile: Minimal, Basic, Standard, Professional, Full or Custom")
set_property(CACHE QUIREWISE_IMAGE_PROFILE PROPERTY STRINGS
    Minimal Basic Standard Professional Full Custom)
set(QUIREWISE_IMAGE_FORMATS "" CACHE STRING
    "Custom Image format list (semicolon- or comma-separated ids); overrides per-format switches when non-empty")
option(QUIREWISE_IMAGE_ENABLE_SCAN
    "Build the public scan session (Vision detection + ImgProc corrections)" ON)
set(QUIREWISE_IMAGE_SCAN_BACKEND "Vision" CACHE STRING
    "Scan backend: Off (no scan) or Vision (public scan session + Vision/ImgProc); the retired M7 legacy helpers are available only from the M7 baseline")
set_property(CACHE QUIREWISE_IMAGE_SCAN_BACKEND PROPERTY STRINGS
    Off Vision)
string(TOUPPER "${QUIREWISE_IMAGE_SCAN_BACKEND}" _qw_scan_backend_uc)
if(_qw_scan_backend_uc STREQUAL "OFF")
    set(_qw_scan_backend "Off")
elseif(_qw_scan_backend_uc STREQUAL "VISION")
    set(_qw_scan_backend "Vision")
elseif(_qw_scan_backend_uc STREQUAL "LEGACY")
    message(FATAL_ERROR "QUIREWISE_IMAGE_SCAN_BACKEND=Legacy was retired: the M7 scan helpers are no longer built; use Vision (default) or Off; M7 remains available as the whole-version fallback")
else()
    message(FATAL_ERROR "QUIREWISE_IMAGE_SCAN_BACKEND must be Off or Vision (got '${QUIREWISE_IMAGE_SCAN_BACKEND}')")
endif()
if(NOT QUIREWISE_IMAGE_ENABLE_SCAN)
    if(NOT _qw_scan_backend STREQUAL "Off")
        message(STATUS "QUIREWISE_IMAGE_ENABLE_SCAN=OFF forces the effective scan backend to Off")
    endif()
    set(_qw_scan_backend "Off")
endif()
set(QW_IMAGE_SCAN_BACKEND_EFFECTIVE "${_qw_scan_backend}")

foreach(_qw_fmt IN LISTS QW_IMAGE_ALL_FORMATS)
    string(TOUPPER "${_qw_fmt}" _qw_fmt_upper)
    option(QUIREWISE_IMAGE_FORMAT_${_qw_fmt_upper}
        "Build Image support for format '${_qw_fmt}' (used only with QUIREWISE_IMAGE_PROFILE=Custom unless listed in QUIREWISE_IMAGE_FORMATS)" OFF)
endforeach()

string(TOLOWER "${QUIREWISE_IMAGE_PROFILE}" _qw_profile_lc)
if(_qw_profile_lc STREQUAL "minimal")
    set(_qw_profile_name "Minimal")
    set(QW_IMAGE_ENABLED_FORMATS "")
elseif(_qw_profile_lc STREQUAL "basic")
    set(_qw_profile_name "Basic")
    set(QW_IMAGE_ENABLED_FORMATS ${QW_IMAGE_BASIC_FORMATS})
elseif(_qw_profile_lc STREQUAL "standard")
    set(_qw_profile_name "Standard")
    set(QW_IMAGE_ENABLED_FORMATS ${QW_IMAGE_STANDARD_FORMATS})
elseif(_qw_profile_lc STREQUAL "professional")
    set(_qw_profile_name "Professional")
    set(QW_IMAGE_ENABLED_FORMATS ${QW_IMAGE_PROFESSIONAL_FORMATS})
elseif(_qw_profile_lc STREQUAL "full")
    set(_qw_profile_name "Full")
    set(QW_IMAGE_ENABLED_FORMATS ${QW_IMAGE_FULL_FORMATS})
elseif(_qw_profile_lc STREQUAL "custom")
    set(_qw_profile_name "Custom")
    set(QW_IMAGE_ENABLED_FORMATS "")
    if(NOT QUIREWISE_IMAGE_FORMATS STREQUAL "")
        string(REPLACE "," ";" _qw_custom "${QUIREWISE_IMAGE_FORMATS}")
        string(REPLACE " " ";" _qw_custom "${_qw_custom}")
        foreach(_qw_fmt IN LISTS _qw_custom)
            if(NOT _qw_fmt STREQUAL "")
                string(TOLOWER "${_qw_fmt}" _qw_fmt_lc)
                list(FIND QW_IMAGE_ALL_FORMATS "${_qw_fmt_lc}" _qw_fmt_idx)
                if(_qw_fmt_idx EQUAL -1)
                    message(FATAL_ERROR
                        "QUIREWISE_IMAGE_FORMATS contains unknown format '${_qw_fmt}'. Known: ${QW_IMAGE_ALL_FORMATS}")
                endif()
                list(APPEND QW_IMAGE_ENABLED_FORMATS "${_qw_fmt_lc}")
            endif()
        endforeach()
    else()
        foreach(_qw_fmt IN LISTS QW_IMAGE_ALL_FORMATS)
            string(TOUPPER "${_qw_fmt}" _qw_fmt_upper)
            if(QUIREWISE_IMAGE_FORMAT_${_qw_fmt_upper})
                list(APPEND QW_IMAGE_ENABLED_FORMATS "${_qw_fmt}")
            endif()
        endforeach()
    endif()
    if(NOT QW_IMAGE_ENABLED_FORMATS)
        message(FATAL_ERROR
            "QUIREWISE_IMAGE_PROFILE=Custom needs a non-empty QUIREWISE_IMAGE_FORMATS list or at least one QUIREWISE_IMAGE_FORMAT_<ID>=ON switch")
    endif()
else()
    message(FATAL_ERROR
        "QUIREWISE_IMAGE_PROFILE must be Minimal, Basic, Standard, Professional, Full or Custom (got '${QUIREWISE_IMAGE_PROFILE}')")
endif()
list(REMOVE_DUPLICATES QW_IMAGE_ENABLED_FORMATS)

if(_qw_profile_name STREQUAL "Full")
    set(QW_IMAGE_BUILD_FULL 1)
    set(QW_IMAGE_CODEC_RAW 1)
    set(QW_IMAGE_CODEC_XCF 1)
    set(QW_IMAGE_CODEC_PIC 1)
    set(QW_IMAGE_CODEC_ICNS 1)
else()
    set(QW_IMAGE_BUILD_FULL 0)
    set(QW_IMAGE_CODEC_RAW 0)
    set(QW_IMAGE_CODEC_XCF 0)
    set(QW_IMAGE_CODEC_PIC 0)
    set(QW_IMAGE_CODEC_ICNS 0)
endif()

function(_qw_image_list_has out_list value out_var)
    list(FIND ${out_list} "${value}" _idx)
    if(_idx EQUAL -1)
        set(${out_var} 0 PARENT_SCOPE)
    else()
        set(${out_var} 1 PARENT_SCOPE)
    endif()
endfunction()

# A PNM-family enablement needs the shared PNM reader.
foreach(_qw_dep_fmt ppm pam)
    list(FIND QW_IMAGE_ENABLED_FORMATS "${_qw_dep_fmt}" _idx)
    if(NOT _idx EQUAL -1)
        list(FIND QW_IMAGE_ENABLED_FORMATS "pnm" _pnm_idx)
        if(_pnm_idx EQUAL -1)
            list(APPEND QW_IMAGE_ENABLED_FORMATS "pnm")
        endif()
    endif()
endforeach()

set(QW_IMAGE_FORMAT_DEFINITIONS "")
foreach(_qw_fmt IN LISTS QW_IMAGE_ALL_FORMATS)
    string(TOUPPER "${_qw_fmt}" _qw_fmt_upper)
    _qw_image_list_has(QW_IMAGE_ENABLED_FORMATS "${_qw_fmt}" _qw_on)
    list(APPEND QW_IMAGE_FORMAT_DEFINITIONS
        "QWIMAGE_ENABLE_FORMAT_${_qw_fmt_upper}=${_qw_on}")
endforeach()
list(APPEND QW_IMAGE_FORMAT_DEFINITIONS
    "QWIMAGE_CODEC_RAW=${QW_IMAGE_CODEC_RAW}"
    "QWIMAGE_CODEC_XCF=${QW_IMAGE_CODEC_XCF}"
    "QWIMAGE_CODEC_PIC=${QW_IMAGE_CODEC_PIC}"
    "QWIMAGE_CODEC_ICNS=${QW_IMAGE_CODEC_ICNS}"
    "QWIMAGE_BUILD_FULL=${QW_IMAGE_BUILD_FULL}"
    "QWIMAGE_ENABLE_SCAN=$<BOOL:${QUIREWISE_IMAGE_ENABLE_SCAN}>"
    "QWIMAGE_BUILD_PROFILE_NAME=\"${_qw_profile_name}\"")

# Derived package/dependency availability.  Keep this in sync with
# src/internal/image_build_features.h.
set(QW_IMAGE_PACKAGE_PNG 0)
set(QW_IMAGE_PACKAGE_BMP 0)
set(QW_IMAGE_PACKAGE_ICO 0)
set(QW_IMAGE_PACKAGE_PNM 0)
set(QW_IMAGE_PACKAGE_QOI 0)
set(QW_IMAGE_PACKAGE_TGA 0)
set(QW_IMAGE_PACKAGE_JPEG 0)
set(QW_IMAGE_PACKAGE_JP2 0)
set(QW_IMAGE_PACKAGE_TIFF 0)
set(QW_IMAGE_PACKAGE_WEBP 0)
set(QW_IMAGE_PACKAGE_JXL 0)
set(QW_IMAGE_PACKAGE_HEIF 0)
set(QW_IMAGE_USE_DEFLATE 0)
set(QW_IMAGE_USE_LZMA 0)
set(QW_IMAGE_USE_BZIP2 0)
set(QW_IMAGE_USE_CCITT 0)

foreach(_qw_fmt IN LISTS QW_IMAGE_ENABLED_FORMATS)
    if(_qw_fmt STREQUAL "bmp" OR _qw_fmt STREQUAL "dib")
        set(QW_IMAGE_PACKAGE_BMP 1)
    endif()
    if(_qw_fmt STREQUAL "ico" OR _qw_fmt STREQUAL "cur")
        set(QW_IMAGE_PACKAGE_ICO 1)
    endif()
    if(_qw_fmt STREQUAL "pnm" OR _qw_fmt STREQUAL "ppm"
       OR _qw_fmt STREQUAL "pam")
        set(QW_IMAGE_PACKAGE_PNM 1)
    endif()
    if(_qw_fmt STREQUAL "qoi")
        set(QW_IMAGE_PACKAGE_QOI 1)
    endif()
    if(_qw_fmt STREQUAL "tga")
        set(QW_IMAGE_PACKAGE_TGA 1)
    endif()
    if(_qw_fmt STREQUAL "png" OR _qw_fmt STREQUAL "apng" OR _qw_fmt STREQUAL "mng"
       OR _qw_fmt STREQUAL "ico" OR _qw_fmt STREQUAL "cur")
        set(QW_IMAGE_PACKAGE_PNG 1)
    endif()
    if(_qw_fmt STREQUAL "jpg" OR _qw_fmt STREQUAL "jng" OR _qw_fmt STREQUAL "dcm")
        set(QW_IMAGE_PACKAGE_JPEG 1)
    endif()
    if(_qw_fmt STREQUAL "jp2" OR _qw_fmt STREQUAL "dcm")
        set(QW_IMAGE_PACKAGE_JP2 1)
    endif()
    if(_qw_fmt STREQUAL "tiff")
        set(QW_IMAGE_PACKAGE_TIFF 1)
    endif()
    if(_qw_fmt STREQUAL "webp")
        set(QW_IMAGE_PACKAGE_WEBP 1)
    endif()
    if(_qw_fmt STREQUAL "jxl")
        set(QW_IMAGE_PACKAGE_JXL 1)
    endif()
    if(_qw_fmt STREQUAL "avif" OR _qw_fmt STREQUAL "heic")
        set(QW_IMAGE_PACKAGE_HEIF 1)
    endif()
    if(_qw_fmt STREQUAL "exr" OR _qw_fmt STREQUAL "psd" OR _qw_fmt STREQUAL "psb"
       OR _qw_fmt STREQUAL "mat" OR _qw_fmt STREQUAL "miff")
        set(QW_IMAGE_USE_DEFLATE 1)
    endif()
    if(_qw_fmt STREQUAL "miff")
        set(QW_IMAGE_USE_LZMA 1)
        set(QW_IMAGE_USE_BZIP2 1)
    endif()
    if(_qw_fmt STREQUAL "cal")
        set(QW_IMAGE_USE_CCITT 1)
    endif()
endforeach()
if(QW_IMAGE_CODEC_XCF)
    set(QW_IMAGE_USE_DEFLATE 1)
endif()
if(QW_IMAGE_CODEC_ICNS)
    set(QW_IMAGE_PACKAGE_PNG 1)
endif()

# One-file per source group enablement (consumed by cmake/sources.cmake).
foreach(_qw_fmt IN LISTS QW_IMAGE_ALL_FORMATS)
    string(TOUPPER "${_qw_fmt}" _qw_fmt_upper)
    _qw_image_list_has(QW_IMAGE_ENABLED_FORMATS "${_qw_fmt}" _qw_on)
set(QW_IMAGE_HAVE_${_qw_fmt_upper} ${_qw_on})
endforeach()

set(QW_IMAGE_ENABLED_TARGETS "")
foreach(_qw_target IN LISTS QW_IMAGE_ALL_TARGETS)
    list(FIND QW_IMAGE_ENABLED_FORMATS "${_qw_target}" _qw_target_idx)
    if(NOT _qw_target_idx EQUAL -1)
        list(APPEND QW_IMAGE_ENABLED_TARGETS "${_qw_target}")
    endif()
endforeach()

set(QW_IMAGE_SUMMARY "${_qw_profile_name}: ${QW_IMAGE_ENABLED_FORMATS}")
message(STATUS "QuirewiseImage format profile: ${QW_IMAGE_SUMMARY}")
