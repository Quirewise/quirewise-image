#ifndef QUIREWISE_IMAGE_FORMAT_STUBS_H
#define QUIREWISE_IMAGE_FORMAT_STUBS_H

/*
 * Compile-time stubs for formats/codecs that are not part of this Image build.
 *
 * This header is included only by non-codec modules (registry, provider,
 * reader, sequence, writer) after the real declarations.  It turns calls to
 * disabled format entry points into constant failure/no-match results so the
 * core glue still compiles without referencing a disabled codec package or
 * implementation.  Codec source files never include this header, and a
 * multi-format codec that is compiled for an enabled sibling is not hidden by
 * these macros where that sibling shares its entry points.
 *
 * A disabled format can also never be selected by the runtime registry; the
 * stubs are a link/compile boundary, not an alternative dispatch path.
 */

#include <stddef.h>

#include "image_build_features.h"
#include "quirewise/types/page.h"
#include "quirewise/types/status.h"

static inline int qwimage__stub_probe(void) { return 0; }
static inline int qwimage__stub_op(void) { return QW_STATUS_ERR_UNSUPPORTED; }
static inline int qwimage__stub_count(void) { return QW_STATUS_ERR_UNSUPPORTED; }
static inline int qwimage__stub_zero(void) { return 0; }

/* Package-backed adapters (formats implemented through a standalone package) */
#if !QWIMAGE_ENABLE_FORMAT_PNG
#define qwimage_png_probe(...) qwimage__stub_probe()
#define qwimage_png_dimensions(...) qwimage__stub_op()
#define qwimage_png_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_JPG
#define qwimage_jpeg_probe(...) qwimage__stub_probe()
#define qwimage_jpeg_decode_page(...) qwimage__stub_op()
#define qwimage_jpeg_encode(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_JP2
#define qwimage_jp2_probe(...) qwimage__stub_probe()
#define qwimage_jp2_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_TIFF
#define qwimage_tiff_probe(...) qwimage__stub_probe()
#define qwimage_tiff_page_count(...) qwimage__stub_count()
#define qwimage_tiff_decode_page(...) qwimage__stub_op()
#define qwimage_tiff_encode(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_WEBP
#define qwimage_webp_probe(...) qwimage__stub_probe()
#define qwimage_webp_decode_page(...) qwimage__stub_op()
#define qwimage_webp_encode(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_JXL
#define qwimage_jxl_probe(...) qwimage__stub_probe()
#define qwimage_jxl_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_AVIF
#define qwimage_avif_probe(...) qwimage__stub_probe()
#define qwimage_avif_decode_page(...) qwimage__stub_op()
#define qwimage_avif_encode(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_HEIC
#define qwimage_heic_probe(...) qwimage__stub_probe()
#define qwimage_heic_decode_page(...) qwimage__stub_op()
#define qwimage_heic_encode(...) qwimage__stub_op()
#endif

/* In-tree codecs.  Shared implementation groups stay available when a
 * sibling format is enabled (BMP/DIB, PCX/DCX, ICO/CUR, PSD/PSB). */
#if !(QWIMAGE_ENABLE_FORMAT_BMP || QWIMAGE_ENABLE_FORMAT_DIB)
#define qwimage_bmp_probe(...) qwimage__stub_probe()
#define qwimage_bmp_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_TGA
#define qwimage_tga_probe(...) qwimage__stub_probe()
#define qwimage_tga_decode_page(...) qwimage__stub_op()
#define qwimage_tga_encode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_GIF
#define qwimage_gif_probe(...) qwimage__stub_probe()
#define qwimage_gif_decode_page(...) qwimage__stub_op()
#define qwimage_gif_frame_count(...) qwimage__stub_count()
#define qwimage_gif_decode_frame(...) qwimage__stub_op()
#define qwimage_gif_timing(...) qwimage__stub_op()
#define qwimage_gif_info(...) qwimage__stub_op()
#define qwimage_gif_frame_rect(...) qwimage__stub_op()
#define qwimage_gif_encode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_APNG
#define qwimage_apng_probe(...) qwimage__stub_probe()
#define qwimage_apng_timing(...) qwimage__stub_op()
#define qwimage_apng_frame_count(...) qwimage__stub_count()
#define qwimage_apng_decode_frame(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_HDR
#define qwimage_hdr_probe(...) qwimage__stub_probe()
#define qwimage_hdr_decode_page(...) qwimage__stub_op()
#define qwimage_hdr_encode(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_QOI
#define qwimage_qoi_probe(...) qwimage__stub_probe()
#define qwimage_qoi_decode_page(...) qwimage__stub_op()
#define qwimage_qoi_encode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_WBMP
#define qwimage_wbmp_probe(...) qwimage__stub_probe()
#define qwimage_wbmp_decode_page(...) qwimage__stub_op()
#define qwimage_wbmp_encode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_PNM
#define qwimage_pnm_probe(...) qwimage__stub_probe()
#define qwimage_pam_probe(...) qwimage__stub_probe()
#define qwimage_pnm_decode_page(...) qwimage__stub_op()
#define qwimage_pnm_encode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_XBM
#define qwimage_xbm_probe(...) qwimage__stub_probe()
#define qwimage_xbm_decode_page(...) qwimage__stub_op()
#define qwimage_xbm_encode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_PCX
#define qwimage_pcx_probe(...) qwimage__stub_probe()
#define qwimage_pcx_decode_page(...) qwimage__stub_op()
#define qwimage_pcx_encode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_PFM
#define qwimage_pfm_probe(...) qwimage__stub_probe()
#define qwimage_pfm_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_DDS
#define qwimage_dds_probe(...) qwimage__stub_probe()
#define qwimage_dds_decode_page(...) qwimage__stub_op()
#define qwimage_dds_encode(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_XPM
#define qwimage_xpm_probe(...) qwimage__stub_probe()
#define qwimage_xpm_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_SGI
#define qwimage_sgi_probe(...) qwimage__stub_probe()
#define qwimage_sgi_decode_page(...) qwimage__stub_op()
#define qwimage_sgi_encode(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_RAS
#define qwimage_ras_probe(...) qwimage__stub_probe()
#define qwimage_ras_decode_page(...) qwimage__stub_op()
#define qwimage_ras_encode(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_DCM
#define qwimage_dcm_probe(...) qwimage__stub_probe()
#define qwimage_dcm_decode_page(...) qwimage__stub_op()
#define qwimage_dcm_frame_count(...) qwimage__stub_count()
#define qwimage_dcm_decode_frame(...) qwimage__stub_op()
#endif
#if !(QWIMAGE_ENABLE_FORMAT_PSD || QWIMAGE_ENABLE_FORMAT_PSB)
#define qwimage_psd_probe(...) qwimage__stub_probe()
#define qwimage_psd_decode_page(...) qwimage__stub_op()
#define qwimage_psd_layer_count(...) qwimage__stub_zero()
#define qwimage_psd_decode_layer(...) qwimage__stub_op()
#define qwimage_psd_decode_channel(...) qwimage__stub_op()
#define qwimage_psd_layer_channel(...) qwimage__stub_op()
#define qwimage_psd_layer_bounds(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_PSB
#define qwimage_psb_probe(...) qwimage__stub_probe()
#define qwimage_psb_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_MIFF
#define qwimage_miff_probe(...) qwimage__stub_probe()
#define qwimage_miff_decode_page(...) qwimage__stub_op()
#define qwimage_miff_encode(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_MNG
#define qwimage_mng_probe(...) qwimage__stub_probe()
#define qwimage_mng_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_JNG
#define qwimage_jng_probe(...) qwimage__stub_probe()
#define qwimage_jng_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_EXR
#define qwimage_exr_probe(...) qwimage__stub_probe()
#define qwimage_exr_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_FITS
#define qwimage_fits_probe(...) qwimage__stub_probe()
#define qwimage_fits_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_CAL
#define qwimage_cals_probe(...) qwimage__stub_probe()
#define qwimage_cals_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_VICAR
#define qwimage_vicar_probe(...) qwimage__stub_probe()
#define qwimage_vicar_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_DPX
#define qwimage_dpx_probe(...) qwimage__stub_probe()
#define qwimage_dpx_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_AVS
#define qwimage_avs_probe(...) qwimage__stub_probe()
#define qwimage_avs_decode_page(...) qwimage__stub_op()
#define qwimage_avs_encode(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_MTV
#define qwimage_mtv_probe(...) qwimage__stub_probe()
#define qwimage_mtv_decode_page(...) qwimage__stub_op()
#define qwimage_mtv_encode(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_DIB
#define qwimage_dib_probe(...) qwimage__stub_probe()
#define qwimage_dib_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_PALM
#define qwimage_palm_probe(...) qwimage__stub_probe()
#define qwimage_palm_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_XWD
#define qwimage_xwd_probe(...) qwimage__stub_probe()
#define qwimage_xwd_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_SIXEL
#define qwimage_sixel_probe(...) qwimage__stub_probe()
#define qwimage_sixel_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_IMTXT
#define qwimage_txt_probe(...) qwimage__stub_probe()
#define qwimage_txt_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_VIFF
#define qwimage_viff_probe(...) qwimage__stub_probe()
#define qwimage_viff_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_OTB
#define qwimage_otb_probe(...) qwimage__stub_probe()
#define qwimage_otb_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_MAT
#define qwimage_mat_probe(...) qwimage__stub_probe()
#define qwimage_mat_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_FF
#define qwimage_farbfeld_probe(...) qwimage__stub_probe()
#define qwimage_farbfeld_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_DCX
#define qwimage_dcx_probe(...) qwimage__stub_probe()
#define qwimage_dcx_page_count(...) qwimage__stub_count()
#define qwimage_dcx_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_AAI
#define qwimage_aai_probe(...) qwimage__stub_probe()
#define qwimage_aai_decode_page(...) qwimage__stub_op()
#define qwimage_aai_encode(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_WPG
#define qwimage_wpg_probe(...) qwimage__stub_probe()
#define qwimage_wpg_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_XV
#define qwimage_xv_probe(...) qwimage__stub_probe()
#define qwimage_xv_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_CIN
#define qwimage_cineon_probe(...) qwimage__stub_probe()
#define qwimage_cineon_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_IPL
#define qwimage_ipl_probe(...) qwimage__stub_probe()
#define qwimage_ipl_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_PGX
#define qwimage_pgx_probe(...) qwimage__stub_probe()
#define qwimage_pgx_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_PDB
#define qwimage_pdb_probe(...) qwimage__stub_probe()
#define qwimage_pdb_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_VIPS
#define qwimage_vips_probe(...) qwimage__stub_probe()
#define qwimage_vips_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_SF3
#define qwimage_sf3_probe(...) qwimage__stub_probe()
#define qwimage_sf3_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_ART
#define qwimage_art_probe(...) qwimage__stub_probe()
#define qwimage_art_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_PICT
#define qwimage_pict_probe(...) qwimage__stub_probe()
#define qwimage_pict_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_FL32
#define qwimage_fl32_probe(...) qwimage__stub_probe()
#define qwimage_fl32_decode_page(...) qwimage__stub_op()
#endif
#if !(QWIMAGE_ENABLE_FORMAT_ICO || QWIMAGE_ENABLE_FORMAT_CUR)
#define qwimage_icon_page_count(...) qwimage__stub_count()
#define qwimage_icon_decode_page(...) qwimage__stub_op()
#define qwimage_icon_decode_best(...) qwimage__stub_op()
#define qwimage_icon_encode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_ENABLE_FORMAT_ICO
#define qwimage_ico_probe(...) qwimage__stub_probe()
#endif
#if !QWIMAGE_ENABLE_FORMAT_CUR
#define qwimage_cur_probe(...) qwimage__stub_probe()
#endif
#if !QWIMAGE_CODEC_RAW
#define qwimage_raw_probe(...) qwimage__stub_probe()
#define qwimage_raw_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_CODEC_XCF
#define qwimage_xcf_probe(...) qwimage__stub_probe()
#define qwimage_xcf_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_CODEC_PIC
#define qwimage_pic_probe(...) qwimage__stub_probe()
#define qwimage_pic_decode_page(...) qwimage__stub_op()
#endif
#if !QWIMAGE_CODEC_ICNS
#define qwimage_icns_probe(...) qwimage__stub_probe()
#define qwimage_icns_page_count(...) qwimage__stub_count()
#define qwimage_icns_decode_page(...) qwimage__stub_op()
#endif

/* WebP animation sequence hooks (source included only when WEBP is enabled). */
#if !QWIMAGE_ENABLE_FORMAT_WEBP
#define qwimage_webp_animation_create(...) qwimage__stub_op()
#define qwimage_webp_animation_create_borrowed(...) qwimage__stub_op()
#define qwimage_webp_animation_free(...) ((void)0)
#define qwimage_webp_animation_canvas(...) qwimage__stub_op()
#define qwimage_webp_animation_loop_count(...) qwimage__stub_op()
#define qwimage_webp_animation_background(...) qwimage__stub_op()
#define qwimage_webp_animation_frame_count(...) qwimage__stub_count()
#define qwimage_webp_animation_frame_info(...) qwimage__stub_op()
#define qwimage_webp_animation_frame_duration(...) qwimage__stub_op()
#define qwimage_webp_animation_read(...) qwimage__stub_op()
#define qwimage_webp_animation_read_rgba(...) qwimage__stub_op()
#define qwimage_webp_animation_frame_page(...) qwimage__stub_op()
#endif

#endif /* QUIREWISE_IMAGE_FORMAT_STUBS_H */
