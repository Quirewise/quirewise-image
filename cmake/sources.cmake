# Explicit source manifest for Quirewise::Image.
#
# Do not replace these lists with file(GLOB...): every source file added,
# moved or removed must be reflected here so a clean build is deterministic.
# Layout and pending migrations are documented in docs/source-layout.md.

set(QW_IMAGE_PROVIDER_SOURCES
    src/provider/image_provider.c)

set(QW_IMAGE_REGISTRY_SOURCES
    src/registry/image_registry.c)

set(QW_IMAGE_READER_SOURCES
    src/reader/image_api.c
src/reader/image_info.c
src/reader/image_browse.c
src/reader/image_stream.c
src/reader/image_frame_info.c
    src/reader/image_decode.c
    src/reader/image_reader.c)

set(QW_IMAGE_WRITER_SOURCES
    src/writer/image_encode.c)

set(QW_IMAGE_SEQUENCE_SOURCES
    src/sequence/image_pages.c
    src/sequence/image_webp_animation.c)

set(QW_IMAGE_INTERNAL_SOURCES
    src/internal/image_folder.c)

# Private QwImagePixels -> Quirewise::Pixel (Quirewise Pixel) adapter (the pixel adapter); not installed
# and not part of the public ABI. Generic pixel algorithms stay in Quirewise Pixel.
set(QW_IMAGE_PIXEL_SOURCES
    src/image_pixel_adapter.c)

# Private Gray8 scan-correction / page-processing module (not installed; no
# public ABI). The policy is kept in Image after the codec migrations (the TIFF/format-family migration).
set(QW_IMAGE_PROCESSING_SOURCES
    src/processing/image_processing.c
    src/processing/scan_geometry.c
    src/processing/scan_advanced_geometry.c
    src/processing/scan_tone.c)

set(QW_IMAGE_CORE_SOURCES
    src/core/natural_sort.c
    src/core/platform_unicode.c)

set(QW_IMAGE_ADAPTER_SOURCES
    src/adapters/heif_adapter.c
    src/adapters/jpeg_adapter.c
    src/adapters/jp2_adapter.c
    src/adapters/jxl_adapter.c
    src/adapters/png_adapter.c
    src/adapters/tiff_adapter.c
    src/adapters/webp_adapter.c)

# Format-family directories under src/formats/. Files still awaiting a
# standalone-package migration stay in src/formats/image; every other in-tree
# codec lives under its family directory.
set(QW_IMAGE_FORMAT_SOURCES
    src/formats/image/optional_codec_stubs.c
    # --- unregistered / probe-only assets (kept, documented; not counted) ---
    src/formats/image/icns_codec.c
    src/formats/image/pic_codec.c
    src/formats/image/raw_parser.c
    src/formats/image/xcf_codec.c
    # --- APNG (frame composition; PNG package handles static PNG) ---
    src/formats/apng/apng_codec.c
    # --- DCX (multi-page PCX) ---
    src/formats/dcx/dcx_codec.c
    # --- DICOM (frame index = DICOM frame number) ---
    src/formats/dicom/dcm_codec.c
    # --- OpenEXR ---
    src/formats/exr/exr_codec.c
    src/formats/exr/exr_dwa.c
    src/formats/exr/exr_piz.c
    # --- GIF (frame index; cross-frame composition not implemented) ---
    src/formats/gif/gif_codec.c
    src/formats/gif/gif_encode.c
    # --- PSD/PSB (index 0 = composite, 1..N = layers) ---
    src/formats/psd/psb_codec.c
    # --- PNM/PPM/PAM ---
    src/formats/pnm/pnm_codec.c
    # --- QOI ---
    src/formats/qoi/qoi_codec.c
    # --- TGA ---
    src/formats/tga/tga_codec.c
    # --- single-file / miscellaneous in-tree codecs ---
    src/formats/misc/aai_codec.c
    src/formats/misc/art_codec.c
    src/formats/misc/avs_mtv_codec.c
    src/formats/misc/bmp_decoder.c
    src/formats/misc/cals_codec.c
    src/formats/misc/cineon_codec.c
    src/formats/misc/dds_codec.c
    src/formats/misc/dib_codec.c
    src/formats/misc/dpx_codec.c
    src/formats/misc/extra_encode.c
    src/formats/misc/farbfeld_codec.c
    src/formats/misc/fits_codec.c
    src/formats/misc/fl32_codec.c
    src/formats/misc/hdr_codec.c
    src/formats/misc/icon_codec.c
    src/formats/misc/ipl_codec.c
    src/formats/misc/jng_codec.c
    src/formats/misc/mat_codec.c
    src/formats/misc/miff_codec.c
    src/formats/misc/mng_codec.c
    src/formats/misc/otb_codec.c
    src/formats/misc/palm_codec.c
    src/formats/misc/pcx_codec.c
    src/formats/misc/pdb_codec.c
    src/formats/misc/pfm_codec.c
    src/formats/misc/pgx_codec.c
    src/formats/misc/pict_codec.c
    src/formats/misc/ras_codec.c
    src/formats/misc/sf3_codec.c
    src/formats/misc/sgi_codec.c
    src/formats/misc/simple_encode.c
    src/formats/misc/sixel_codec.c
    src/formats/misc/txt_codec.c
    src/formats/misc/vicar_codec.c
    src/formats/misc/viff_codec.c
    src/formats/misc/vips_codec.c
    src/formats/misc/wbmp_codec.c
    src/formats/misc/wpg_codec.c
    src/formats/misc/xbm_codec.c
    src/formats/misc/xpm_codec.c
    src/formats/misc/xpm_color_names.c
    src/formats/misc/xv_codec.c
    src/formats/misc/xwd_codec.c)

set(QW_IMAGE_SOURCES
    ${QW_IMAGE_PROVIDER_SOURCES}
    ${QW_IMAGE_REGISTRY_SOURCES}
    ${QW_IMAGE_READER_SOURCES}
    ${QW_IMAGE_WRITER_SOURCES}
    ${QW_IMAGE_SEQUENCE_SOURCES}
    ${QW_IMAGE_INTERNAL_SOURCES}
    ${QW_IMAGE_PIXEL_SOURCES}
    ${QW_IMAGE_PROCESSING_SOURCES}
    ${QW_IMAGE_CORE_SOURCES}
    ${QW_IMAGE_ADAPTER_SOURCES}
    ${QW_IMAGE_FORMAT_SOURCES})

# Private include roots. Public consumers only see include/.
set(QW_IMAGE_PRIVATE_INCLUDE_DIRS
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/adapters"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/formats/image"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/internal"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/processing"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/provider"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/reader"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/registry"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/sequence"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/writer")
