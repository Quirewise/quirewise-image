# Explicit source manifest for Quirewise::Image.
#
# Do not replace these lists with file(GLOB...): every source file added,
# moved or removed must be reflected here so a clean build is deterministic.
# Layout and pending migrations are documented in docs/source-layout.md.

set(QW_IMAGE_PROVIDER_SOURCES
    src/provider/image_provider.c)

set(QW_IMAGE_REGISTRY_SOURCES
    src/registry/image_registry.c
    src/registry/image_build.c
    src/registry/image_adapter_info.c)

set(QW_IMAGE_READER_SOURCES
    src/reader/image_api.c
src/reader/image_info.c
    src/reader/image_browse.c
    src/reader/image_transform.c
    src/reader/image_edit.c
    src/reader/image_edit_angle.c
    src/reader/image_edit_parts.c
    src/reader/image_stream.c
src/reader/image_frame_info.c
    src/reader/image_decode.c
    src/reader/image_reader.c)

set(QW_IMAGE_WRITER_SOURCES
    src/writer/image_encode.c)

set(QW_IMAGE_SEQUENCE_SOURCES
    src/sequence/image_pages.c)
if(QW_IMAGE_HAVE_WEBP)
    list(APPEND QW_IMAGE_SEQUENCE_SOURCES
        src/sequence/image_webp_animation.c)
endif()

set(QW_IMAGE_INTERNAL_SOURCES
    src/internal/image_folder.c)

# Private QwImagePixels -> Quirewise::Pixel (Quirewise Pixel) adapter (the pixel adapter); not installed
# and not part of the public ABI. Generic pixel algorithms stay in Quirewise Pixel.
set(QW_IMAGE_PIXEL_SOURCES
    src/image_pixel_adapter.c)

# Scan session (Vision detection + ImgProc corrections). The M7 private
# Gray8 scan-correction helpers (src/processing) were retired: they are not
# built or duplicated any more; the whole M7 baseline remains the fallback.
if(NOT QUIREWISE_IMAGE_ENABLE_SCAN)
    set(QW_IMAGE_SCAN_BACKEND_EFFECTIVE "Off")
endif()
set(QW_IMAGE_SCAN_SOURCES "")
if(QW_IMAGE_SCAN_BACKEND_EFFECTIVE STREQUAL "Vision")
    set(QW_IMAGE_SCAN_SOURCES
        src/scan/image_scan_session.c
        src/scan/image_scan_ops.c)
endif()

set(QW_IMAGE_CORE_SOURCES
    src/core/natural_sort.c
    src/core/platform_unicode.c)

set(QW_IMAGE_ADAPTER_SOURCES "")
if(QW_IMAGE_HAVE_PNG OR QW_IMAGE_HAVE_APNG OR QW_IMAGE_HAVE_MNG
   OR QW_IMAGE_HAVE_ICO OR QW_IMAGE_HAVE_CUR OR QW_IMAGE_CODEC_ICNS)
    list(APPEND QW_IMAGE_ADAPTER_SOURCES src/adapters/png_adapter.c)
endif()
if(QW_IMAGE_HAVE_JPG)
    list(APPEND QW_IMAGE_ADAPTER_SOURCES src/adapters/jpeg_adapter.c)
endif()
if(QW_IMAGE_HAVE_JP2)
    list(APPEND QW_IMAGE_ADAPTER_SOURCES src/adapters/jp2_adapter.c)
endif()
if(QW_IMAGE_HAVE_TIFF)
    list(APPEND QW_IMAGE_ADAPTER_SOURCES src/adapters/tiff_adapter.c)
endif()
if(QW_IMAGE_HAVE_WEBP)
    list(APPEND QW_IMAGE_ADAPTER_SOURCES src/adapters/webp_adapter.c)
endif()
if(QW_IMAGE_HAVE_JXL)
    list(APPEND QW_IMAGE_ADAPTER_SOURCES src/adapters/jxl_adapter.c)
endif()
if(QW_IMAGE_HAVE_AVIF OR QW_IMAGE_HAVE_HEIC)
    list(APPEND QW_IMAGE_ADAPTER_SOURCES src/adapters/heif_adapter.c)
endif()

# Format-family directories under src/formats/. Files still awaiting a
# standalone-package migration stay in src/formats/image; every other in-tree
# codec lives under its family directory.
set(QW_IMAGE_FORMAT_SOURCES "")

# --- unregistered / probe-only assets: Full only -------------------------
if(QW_IMAGE_CODEC_RAW)
    list(APPEND QW_IMAGE_FORMAT_SOURCES
        src/formats/image/optional_codec_stubs.c
        src/formats/image/raw_parser.c)
endif()
if(QW_IMAGE_CODEC_ICNS)
    list(APPEND QW_IMAGE_FORMAT_SOURCES src/formats/image/icns_codec.c)
endif()
if(QW_IMAGE_CODEC_PIC)
    list(APPEND QW_IMAGE_FORMAT_SOURCES src/formats/image/pic_codec.c)
endif()
if(QW_IMAGE_CODEC_XCF)
    list(APPEND QW_IMAGE_FORMAT_SOURCES src/formats/image/xcf_codec.c)
endif()

# --- per-format / shared codec source groups -----------------------------
if(QW_IMAGE_HAVE_APNG)
    list(APPEND QW_IMAGE_FORMAT_SOURCES src/formats/apng/apng_codec.c)
endif()
if(QW_IMAGE_HAVE_DCX)
    list(APPEND QW_IMAGE_FORMAT_SOURCES src/formats/dcx/dcx_codec.c)
endif()
if(QW_IMAGE_HAVE_DCM)
    list(APPEND QW_IMAGE_FORMAT_SOURCES src/formats/dicom/dcm_codec.c)
endif()
if(QW_IMAGE_HAVE_EXR)
    list(APPEND QW_IMAGE_FORMAT_SOURCES
        src/formats/exr/exr_codec.c
        src/formats/exr/exr_dwa.c
        src/formats/exr/exr_piz.c)
endif()
if(QW_IMAGE_HAVE_GIF)
    list(APPEND QW_IMAGE_FORMAT_SOURCES
        src/formats/gif/gif_codec.c
        src/formats/gif/gif_encode.c)
endif()
if(QW_IMAGE_HAVE_PSD OR QW_IMAGE_HAVE_PSB)
    list(APPEND QW_IMAGE_FORMAT_SOURCES src/formats/psd/psb_codec.c)
endif()
if(QW_IMAGE_HAVE_PNM OR QW_IMAGE_HAVE_PPM OR QW_IMAGE_HAVE_PAM)
    list(APPEND QW_IMAGE_FORMAT_SOURCES src/formats/pnm/pnm_codec.c)
endif()
if(QW_IMAGE_HAVE_QOI)
    list(APPEND QW_IMAGE_FORMAT_SOURCES src/formats/qoi/qoi_codec.c)
endif()
if(QW_IMAGE_HAVE_TGA)
    list(APPEND QW_IMAGE_FORMAT_SOURCES src/formats/tga/tga_codec.c)
endif()

# individual in-tree codec files
set(QW_IMAGE_MISC_FORMAT_FILES
    AAI:aai_codec.c ART:art_codec.c CAL:cals_codec.c CIN:cineon_codec.c
    DDS:dds_codec.c DIB:dib_codec.c DPX:dpx_codec.c FF:farbfeld_codec.c
    FITS:fits_codec.c FL32:fl32_codec.c HDR:hdr_codec.c IPL:ipl_codec.c
    JNG:jng_codec.c MAT:mat_codec.c MIFF:miff_codec.c MNG:mng_codec.c
    OTB:otb_codec.c PALM:palm_codec.c PDB:pdb_codec.c PFM:pfm_codec.c
    PGX:pgx_codec.c PICT:pict_codec.c RAS:ras_codec.c SF3:sf3_codec.c
    SGI:sgi_codec.c SIXEL:sixel_codec.c IMTXT:txt_codec.c VICAR:vicar_codec.c
    VIFF:viff_codec.c VIPS:vips_codec.c WBMP:wbmp_codec.c WPG:wpg_codec.c
    XBM:xbm_codec.c XPM:xpm_codec.c XV:xv_codec.c XWD:xwd_codec.c)
foreach(_qw_entry IN LISTS QW_IMAGE_MISC_FORMAT_FILES)
    string(REPLACE ":" ";" _qw_parts "${_qw_entry}")
    list(GET _qw_parts 0 _qw_fmt)
    list(GET _qw_parts 1 _qw_file)
    if(QW_IMAGE_HAVE_${_qw_fmt})
        list(APPEND QW_IMAGE_FORMAT_SOURCES src/formats/misc/${_qw_file})
    endif()
endforeach()
if(QW_IMAGE_HAVE_XPM)
    list(APPEND QW_IMAGE_FORMAT_SOURCES
        src/formats/misc/xpm_codec.c
        src/formats/misc/xpm_color_names.c)
endif()
if(QW_IMAGE_HAVE_BMP OR QW_IMAGE_HAVE_DIB)
    list(APPEND QW_IMAGE_FORMAT_SOURCES src/formats/misc/bmp_decoder.c)
endif()
if(QW_IMAGE_HAVE_PCX OR QW_IMAGE_HAVE_DCX)
    list(APPEND QW_IMAGE_FORMAT_SOURCES src/formats/misc/pcx_codec.c)
endif()
if(QW_IMAGE_HAVE_ICO OR QW_IMAGE_HAVE_CUR)
    list(APPEND QW_IMAGE_FORMAT_SOURCES src/formats/misc/icon_codec.c)
endif()
if(QW_IMAGE_HAVE_AVS OR QW_IMAGE_HAVE_MTV)
    list(APPEND QW_IMAGE_FORMAT_SOURCES
        src/formats/misc/avs_mtv_codec.c)
endif()
if(QW_IMAGE_HAVE_AVS OR QW_IMAGE_HAVE_MTV OR QW_IMAGE_HAVE_MIFF
   OR QW_IMAGE_HAVE_PAM OR QW_IMAGE_HAVE_PPM OR QW_IMAGE_HAVE_QOI
   OR QW_IMAGE_HAVE_TGA)
    list(APPEND QW_IMAGE_FORMAT_SOURCES
        src/formats/misc/simple_encode.c)
endif()
if(QW_IMAGE_HAVE_DDS OR QW_IMAGE_HAVE_HDR OR QW_IMAGE_HAVE_PCX
   OR QW_IMAGE_HAVE_RAS OR QW_IMAGE_HAVE_SGI)
    list(APPEND QW_IMAGE_FORMAT_SOURCES
        src/formats/misc/extra_encode.c)
endif()
list(REMOVE_DUPLICATES QW_IMAGE_FORMAT_SOURCES)

set(QW_IMAGE_PRECISION_SOURCES
    src/precision/image_pixels16.c
    src/precision/image_metadata.c
    src/precision/image_apng_write.c)

set(QW_IMAGE_SOURCES
    ${QW_IMAGE_PROVIDER_SOURCES}
    ${QW_IMAGE_REGISTRY_SOURCES}
    ${QW_IMAGE_READER_SOURCES}
    ${QW_IMAGE_WRITER_SOURCES}
    ${QW_IMAGE_SEQUENCE_SOURCES}
    ${QW_IMAGE_INTERNAL_SOURCES}
    ${QW_IMAGE_PIXEL_SOURCES}
    ${QW_IMAGE_SCAN_SOURCES}
    ${QW_IMAGE_CORE_SOURCES}
    ${QW_IMAGE_PRECISION_SOURCES}
    ${QW_IMAGE_ADAPTER_SOURCES}
    ${QW_IMAGE_FORMAT_SOURCES})

# Private include roots. Public consumers only see include/.
set(QW_IMAGE_PRIVATE_INCLUDE_DIRS
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/adapters"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/formats/image"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/internal"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/scan"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/provider"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/reader"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/registry"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/sequence"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/writer")
