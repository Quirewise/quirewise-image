#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/image/pixels.h"

#ifndef QUIREWISE_IMAGE_FORMAT_DATA_DIR
#  define QUIREWISE_IMAGE_FORMAT_DATA_DIR "."
#endif

typedef struct FormatCase {
    const char *file;
    const char *reference;
    uint32_t width;
    uint32_t height;
    unsigned tolerance; /* per-sample tolerance for lossy codecs */
} FormatCase;

static const FormatCase format_cases[] = {
    {"jxl_lossless_32x24.jxl", "jxl_lossless_32x24.jxl.rgb24", 32, 24, 0},
    /* JPEG XL container (jxlc / jxlp) and prefix-coded grayscale fixtures from
     * the standalone quirewise-jxl package; expected pixels come from libjxl. */
    {"jxl_lossless_32x24_jxlc.jxl", "jxl_lossless_32x24.jxl.rgb24", 32, 24, 0},
    {"jxl_lossless_32x24_jxlp.jxl", "jxl_lossless_32x24.jxl.rgb24", 32, 24, 0},
    {"jxl_gray_16x16_random.jxl", "jxl_gray_16x16_random.jxl.rgb24", 16, 16, 0},
    {"avif_lossless_32x24.avif", "avif_lossless_32x24.avif.rgb24", 32, 24, 0},
    {"avif_plain_32x24.avif", "avif_plain_32x24.avif.rgb24", 32, 24, 0},
    {"avif_420_matrix6_32x24.avif", "avif_420_matrix6_32x24.avif.rgb24",
     32, 24, 0},
    {"avif_cdef_fi_32x24.avif", "avif_cdef_fi_32x24.avif.rgb24", 32, 24, 0},
    {"avif_sgr_96x96.avif", "avif_sgr_96x96.avif.rgb24", 96, 96, 0},
    {"avif_lr_64x64.avif", "avif_lr_64x64.avif.rgb24", 64, 64, 0},
    {"avif_svt_64x64.avif", "avif_svt_64x64.avif.rgb24", 64, 64, 0},
    {"avif_svt_128x96.avif", "avif_svt_128x96.avif.rgb24", 128, 96, 0},
    {"avif_rav1e_128x96.avif", "avif_rav1e_128x96.avif.rgb24", 128, 96, 0},
    {"avif_ramp_256x256.avif", "avif_ramp_256x256.avif.rgb24", 256, 256, 0},
    {"avif_aom444_64x48.avif", "avif_aom444_64x48.avif.rgb24", 64, 48, 0},
    {"avif_rav1e420_64x48.avif", "avif_rav1e420_64x48.avif.rgb24", 64, 48, 0},
    {"heic_intra_32x24.heic", "heic_intra_32x24.heic.rgb24", 32, 24, 0},
    {"heic_rows_128x96.heic", "heic_rows_128x96.heic.rgb24", 128, 96, 0},
    {"psd16_16x16.psd", "rgb16_16x16.rgb24", 16, 16, 0},
    {"psd-layered.psd", "psd-layered.psd.rgb24", 8, 8, 0},
    {"ipl_16x12.ipl", "ipl_16x12.ipl.rgb24", 16, 12, 1},
    {"cineon_10bit_8x4.cin", "cineon_10bit_8x4.cin.rgb24", 8, 4, 0},
    {"palm_16x12_4bit.palm", "palm_16x12_4bit.palm.rgb24", 16, 12, 0},
    {"pdb_8x4.pdb", "pdb_8x4.pdb.rgb24", 8, 4, 0},
    {"psb16_16x16.psb", "rgb16_16x16.rgb24", 16, 16, 0},
    {"psd_cmyk_8x8.psd", "psd_cmyk_8x8.psd.rgb24", 8, 8, 0},
    {"psd_cmyk16_16x12.psd", "psd_cmyk16_16x12.psd.rgb24", 16, 12, 1},
    {"psd_lab8_4x2.psd", "psd_lab8_4x2.psd.rgb24", 4, 2, 2},
    {"psd_lab16_4x2.psd", "psd_lab16_4x2.psd.rgb24", 4, 2, 2},
    {"psd_gray16_8x8.psd", "psd_gray16_8x8.psd.rgb24", 8, 8, 0},
    {"tiff_cmyk8_16x12.tif", "tiff_cmyk8_16x12.tif.rgb24", 16, 12, 1},
    {"tiff_cmyk16_16x12.tif", "tiff_cmyk16_16x12.tif.rgb24", 16, 12, 1},
    {"tiff_cmyk_jpeg_16x12.tif", "tiff_cmyk_jpeg_16x12.tif.rgb24",
     16, 12, 1},
    {"hdr_rle_24x16.hdr", "hdr_rle_24x16.hdr.rgb24", 24, 16, 0},
    {"hdr_flat_8x6.hdr", "hdr_flat_8x6.hdr.rgb24", 8, 6, 0},
    {"hdr_solid_8x6.hdr", "hdr_solid_8x6.hdr.rgb24", 8, 6, 0},
    {"fits_16bit_8x6.fits", "fits_16bit_8x6.fits.rgb24", 8, 6, 0},
    {"fits_8bit_8x4.fits", "fits_8bit_8x4.fits.rgb24", 8, 4, 0},
    {"fits_float32_8x4.fits", "fits_float32_8x4.fits.rgb24", 8, 4, 0},
    {"cals_64x48.cal", "cals_64x48.cal.rgb24", 64, 48, 0},
    {"vicar_16x12.vic", "vicar_16x12.vic.rgb24", 16, 12, 0},
    {"vicar_8x6_gray.vic", "vicar_8x6_gray.vic.rgb24", 8, 6, 0},
    {"dcm_encap_jpeg_16x12.dcm", "dcm_encap_jpeg_16x12.dcm.rgb24",
     16, 12, 1},
    {"dcm_encap_j2k_16x12.dcm", "dcm_encap_j2k_16x12.dcm.rgb24",
     16, 12, 0},
    {"dcm_rle_rgb_8x6.dcm", "dcm_rle_rgb_8x6.dcm.rgb24", 8, 6, 0},
    {"dcm_rle_gray16_8x6.dcm", "dcm_rle_gray16_8x6.dcm.rgb24", 8, 6, 0},
    {"dcm_2frame_native_24x16.dcm",
     "dcm_2frame_native_24x16.dcm.rgb24", 24, 16, 0},
    {"dcm_2frame_jpeg_24x16.dcm",
     "dcm_2frame_jpeg_24x16.dcm.rgb24", 24, 16, 2},
    {"dpx_8bit_16x12.dpx", "dpx_8bit_16x12.dpx.rgb24", 16, 12, 0},
    {"dpx_16bit_16x12.dpx", "dpx_16bit_16x12.dpx.rgb24", 16, 12, 0},
    {"dpx_10bit_16x12.dpx", "dpx_10bit_16x12.dpx.rgb24", 16, 12, 0},
    {"dpx_gray_16x12.dpx", "dpx_gray_16x12.dpx.rgb24", 16, 12, 0},
    {"dpx_rgba_16x12.dpx", "dpx_rgba_16x12.dpx.rgb24", 16, 12, 0},
    {"avs_8x6.avs", "avs_8x6.avs.rgb24", 8, 6, 0},
    {"mtv_8x6.mtv", "mtv_8x6.mtv.rgb24", 8, 6, 0},
    {"dib_24bit_8x6.dib", "dib_24bit_8x6.dib.rgb24", 8, 6, 0},
    {"dib_rle8_8x6.dib", "dib_rle8_8x6.dib.rgb24", 8, 6, 0},
    {"dib_1bit_8x6.dib", "dib_1bit_8x6.dib.rgb24", 8, 6, 0},
    {"palm_8x6.palm", "palm_8x6.palm.rgb24", 8, 6, 0},
    {"palm_24x24.palm", "palm_24x24.palm.rgb24", 24, 24, 0},
    {"xwd_8bit_8x6.xwd", "xwd_8bit_8x6.xwd.rgb24", 8, 6, 0},
    {"xwd_24bit_8x6.xwd", "xwd_24bit_8x6.xwd.rgb24", 8, 6, 0},
    {"xwd_32bit_8x6.xwd", "xwd_32bit_8x6.xwd.rgb24", 8, 6, 0},
    {"xwd_1bit_8x6.xwd", "xwd_1bit_8x6.xwd.rgb24", 8, 6, 0},
    {"sixel_16x12.sixel", "sixel_16x12.sixel.rgb24", 16, 12, 0},
    {"sixel_64x48.sixel", "sixel_64x48.sixel.rgb24", 64, 48, 0},
    {"pcx_1bit_24x16.pcx", "pcx_1bit_24x16.pcx.rgb24", 24, 16, 0},
    {"ras_1bit_24x16.ras", "ras_1bit_24x16.ras.rgb24", 24, 16, 0},
    {"ras_8bit_24x16.ras", "ras_8bit_24x16.ras.rgb24", 24, 16, 0},
    {"txt_8bit_5x4.imtxt", "txt_8bit_5x4.imtxt.rgb24", 5, 4, 0},
    {"txt_gray_5x4.imtxt", "txt_gray_5x4.imtxt.rgb24", 5, 4, 0},
    {"exr_b44_24x16.exr", "exr_b44_24x16.exr.rgb24", 24, 16, 0},
    {"exr_b44a_24x16.exr", "exr_b44a_24x16.exr.rgb24", 24, 16, 0},
    {"exr_pxr24_24x16.exr", "exr_pxr24_24x16.exr.rgb24", 24, 16, 0},
    {"exr_piz_24x16.exr", "exr_piz_24x16.exr.rgb24", 24, 16, 0},
    {"tiff_pred3_lzw_32f.tif", "tiff_pred3_lzw_32f.tif.rgb24",
     16, 12, 0},
    {"tiff_pred3_zip_32f.tif", "tiff_pred3_zip_32f.tif.rgb24",
     24, 16, 0},
    {"tiff_pred3_gray_32f.tif", "tiff_pred3_gray_32f.tif.rgb24",
     24, 16, 0},
    {"tiff_pred3_lzw_64f.tif", "tiff_pred3_lzw_64f.tif.rgb24",
     24, 16, 0},
    {"tiff_pred3_be_32f.tif", "tiff_pred3_be_32f.tif.rgb24",
     24, 16, 0},
    {"tiff_pred3_lzw_16f.tif", "tiff_pred3_lzw_16f.tif.rgb24",
     24, 16, 0},
    {"dpx_12bit_24x16.dpx", "dpx_12bit_24x16.dpx.rgb24", 24, 16, 0},
    {"dpx_12bit_gray_24x16.dpx", "dpx_12bit_gray_24x16.dpx.rgb24",
     24, 16, 0},
    {"ico_png_entry_16x16.ico", "ico_png_entry_16x16.ico.rgb24",
     16, 16, 0},
    {"pam_rgba_24x16.pam", "pam_rgba_24x16.pam.rgb24", 24, 16, 0},
    {"pam_cmyk_24x16.pam", "pam_cmyk_24x16.pam.rgb24", 24, 16, 0},
    {"png_rgb16_24x16.png", "png_rgb16_24x16.png.rgb24", 24, 16, 0},
    {"png_gray4_24x16.png", "png_gray4_24x16.png.rgb24", 24, 16, 0},
    {"fits_rgb_24x16.fits", "fits_rgb_24x16.fits.rgb24", 24, 16, 0},
    {"farbfeld_rgba16_24x16.ff", "farbfeld_rgba16_24x16.ff.rgb24",
     24, 16, 0},
    {"dcx_2page_8x4.dcx", "dcx_2page_8x4.dcx.rgb24", 8, 4, 0},
    {"apng_3frame_16x8.apng", "apng_3frame_16x8.apng.rgb24", 16, 8, 0},
    {"aai_rgb_24x16.aai", "aai_rgb_24x16.aai.rgb24", 24, 16, 0},
    {"miff_bzip_24x16.miff", "miff_bzip_24x16.miff.rgb24", 24, 16, 0},
    {"wpg_rgb_24x16.wpg", "wpg_rgb_24x16.wpg.rgb24", 24, 16, 0},
    {"xv_rgb_24x16.xv", "xv_rgb_24x16.xv.rgb24", 24, 16, 0},
    {"pgx_gray_24x16.pgx", "pgx_gray_24x16.pgx.rgb24", 24, 16, 0},
    {"pgx_gray16_24x16.pgx", "pgx_gray16_24x16.pgx.rgb24", 24, 16, 0},
    {"vips_gray_24x16.vips", "vips_gray_24x16.vips.rgb24", 24, 16, 0},
    {"sf3_rgb16_24x16.sf3", "sf3_rgb16_24x16.sf3.rgb24", 24, 16, 1},
    {"art_mono_24x16.art", "art_mono_24x16.art.rgb24", 24, 16, 0},
    {"pict_rgb_24x16.pict", "pict_rgb_24x16.pict.rgb24", 24, 16, 0},
    {"pict_rgb_32x24.pict", "pict_rgb_32x24.pict.rgb24", 32, 24, 0},
    {"fl32_rgb_24x16.fl32", "fl32_rgb_24x16.fl32.rgb24", 24, 16, 0},
    {"fl32_rgb_8x4.fl32", "fl32_rgb_8x4.fl32.rgb24", 8, 4, 0},
    {"png_interlaced_24x16.png", "png_interlaced_24x16.png.rgb24", 24,
     16, 0},
    {"png_interlaced_gray4_24x16.png",
     "png_interlaced_gray4_24x16.png.rgb24", 24, 16, 0},
    {"bmp_alphabitfields_24x16.bmp",
     "bmp_alphabitfields_24x16.bmp.rgb24", 24, 16, 0},
    {"sgi_rgba_24x16.sgi", "sgi_rgba_24x16.sgi.rgb24", 24, 16, 0},
    {"miff_rle_24x16.miff", "miff_rle_24x16.miff.rgb24", 24, 16, 0},
    {"miff_zip_24x16.miff", "miff_zip_24x16.miff.rgb24", 24, 16, 0},
    {"miff_alpha_24x16.miff", "miff_alpha_24x16.miff.rgb24", 24, 16,
     0},
    {"miff_pseudo_24x16.miff", "miff_pseudo_24x16.miff.rgb24", 24,
     16, 0},
    {"psd_zip8_24x16.psd", "psd_zip8_24x16.psd.rgb24", 24, 16, 0},
    {"psb_zip8_24x16.psb", "psb_zip8_24x16.psb.rgb24", 24, 16, 0},
    {"psd_indexed_24x16.psd", "psd_indexed_24x16.psd.rgb24", 24,
     16, 0},
    {"psd_bitmap_24x16.psd", "psd_bitmap_24x16.psd.rgb24", 24, 16,
     0},
    {"viff_rgb_24x16.viff", "viff_rgb_24x16.viff.rgb24", 24, 16, 0},
    {"viff_rgba_24x16.viff", "viff_rgba_24x16.viff.rgb24", 24, 16, 0},
    {"otb_bilevel_16x8.otb", "otb_bilevel_16x8.otb.rgb24", 16, 8, 0},
    {"bigtiff_rgb_24x16.tif", "bigtiff_rgb_24x16.tif.rgb24", 24, 16,
     0},
    {"tiff_ycbcr_24x16.tif", "tiff_ycbcr_24x16.tif.rgb24", 24, 16,
     0},
    {"tiff_u32_24x16.tif", "tiff_u32_24x16.tif.rgb24", 24, 16, 0},
    {"tiff_orient3_24x16.tif", "tiff_orient3_24x16.tif.rgb24", 24,
     16, 0},
    {"tiff_orient6_24x16.tif", "tiff_orient6_24x16.tif.rgb24", 16,
     24, 0},
    {"miff_lzma_24x16.miff", "miff_lzma_24x16.miff.rgb24", 24, 16,
     0},
    {"miff_float_24x16.miff", "miff_float_24x16.miff.rgb24", 24,
     16, 0},
    {"otb_bilevel_300x10.otb", "otb_bilevel_300x10.otb.rgb24", 300, 10,
     0},
    {"mat_rgb_24x16.mat", "mat_rgb_24x16.mat.rgb24", 24, 16, 0},
    {"mat_gray_24x16.mat", "mat_gray_24x16.mat.rgb24", 24, 16, 0},
    {"mat_rgb_200x150.mat", "mat_rgb_200x150.mat.rgb24", 200, 150,
     0},
    {"mat_compressed_24x16.mat", "mat_compressed_24x16.mat.rgb24",
     24, 16, 0},
    {"sgi16_16x16.sgi", "rgb16_16x16.rgb24", 16, 16, 0},
    {"sample32x24.dds", "sample32x24.dds.rgb24", 32, 24, 0},
    {"dds_dxt3_8x8.dds", "dds_dxt3_8x8.dds.rgb24", 8, 8, 0},
    {"dds_dxt5_16x12.dds", "dds_dxt5_16x12.dds.rgb24", 16, 12, 0},
    {"dds_bc4_8x8.dds", "dds_bc4_8x8.dds.rgb24", 8, 8, 0},
    {"dds_bc5_8x8.dds", "dds_bc5_8x8.dds.rgb24", 8, 8, 0},
    {"dds_rgb24_8x8.dds", "dds_rgb24_8x8.dds.rgb24", 8, 8, 0},
    {"jng_rgb_8x6.jng", "jng_rgb_8x6.jng.rgb24", 8, 6, 8},
    {"jng_alpha_8x6.jng", "jng_alpha_8x6.jng.rgb24", 8, 6, 6},
    {"sample32x24.pfm", "sample32x24.pfm.rgb24", 32, 24, 0},
    {"sample32x24.ras", "sample32x24.ras.rgb24", 32, 24, 0},
    {"sample32x24.wbmp", "sample32x24.wbmp.rgb24", 32, 24, 0},
    {"sample32x24.xbm", "sample32x24.xbm.rgb24", 32, 24, 0},
    {"sample32x24.pam", "sample32x24.pam.rgb24", 32, 24, 0},
    {"sample32x24.pnm", "sample32x24.pnm.rgb24", 32, 24, 0},
    {"sample32x24.cur", "sample32x24.cur.rgb24", 32, 24, 0},
    {"sample32x24.mng", "sample32x24.mng.rgb24", 32, 24, 0},
    {"sample32x24.jp2", "sample32x24.jp2.rgb24", 32, 24, 0},
    {"sample32x24.xpm", "sample32x24.xpm.rgb24", 32, 24, 0},
    {"miff16_32x24.miff", "miff16_32x24.miff.rgb24", 32, 24, 0},
    {"exr_float_32x24.exr", "exr_float_32x24.exr.rgb24", 32, 24, 0},
    {"exr_rle_32x24.exr", "exr_rle_32x24.exr.rgb24", 32, 24, 0},
    {"exr_half_zip_32x24.exr", "exr_half_zip_32x24.exr.rgb24", 32, 24, 0},
    {"dcm-gray8_5x4.dcm", "dcm-gray8_5x4.rgb24", 5, 4, 0},
    {"dcm-rgb16_5x4.dcm", "dcm-rgb16_5x4.rgb24", 5, 4, 0},
    {"cmyk_32x24.jpg", "cmyk_32x24.jpg.rgb24", 32, 24, 2},
    {"bmp_rle8_16x12.bmp", "bmp_rle8_16x12.bmp.rgb24", 16, 12, 0},
    {"bmp_rle4_8x2.bmp", "bmp_rle4_8x2.bmp.rgb24", 8, 2, 0},
    {"tiff_tiled_16x12.tif", "tiff_tiled_16x12.tif.rgb24", 16, 12, 0},
    {"ico_multi_16_32_48.ico", "ico_multi_16_32_48.ico.rgb24", 48, 48, 0},
    {"tiff_g4_64x48.tif", "tiff_g4_64x48.tif.rgb24", 64, 48, 0},
    {"tiff_g3_64x48.tif", "tiff_g3_64x48.tif.rgb24", 64, 48, 0},
    {"tiff_g32d_64x48.tif", "tiff_g32d_64x48.tif.rgb24", 64, 48, 0},
    {"tiff_float32_16x12.tif", "tiff_float32_16x12.tif.rgb24", 16, 12, 0},
    {"tiff_gray_float_16x12.tif", "tiff_gray_float_16x12.tif.rgb24",
     16, 12, 0},
    {"gray4_16x12.tif", "gray4_16x12.tif.rgb24", 16, 12, 0},
    {"packbits_rgb_24x16.tif", "packbits_rgb_24x16.tif.rgb24", 24, 16, 0},
    {"palette4_16x12.tif", "palette4_16x12.tif.rgb24", 16, 12, 0}};

static unsigned char *read_file(const char *name, size_t *size) {
    char path[1024];
    FILE *file;
    unsigned char *data;
    long length;

    snprintf(path, sizeof(path), "%s/%s", QUIREWISE_IMAGE_FORMAT_DATA_DIR, name);
    file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    length = ftell(file);
    if (length <= 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    data = (unsigned char *)malloc((size_t)length);
    if (data == NULL) {
        fclose(file);
        return NULL;
    }
    if (fread(data, 1, (size_t)length, file) != (size_t)length) {
        free(data);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *size = (size_t)length;
    return data;
}

static int check_case(const FormatCase *test) {
    size_t data_size = 0;
    size_t reference_size = 0;
    unsigned char *data = read_file(test->file, &data_size);
    unsigned char *reference = read_file(test->reference, &reference_size);
    QwImagePixels image;
    size_t pixels;
    size_t index;
    int rc;

    if (data == NULL) {
        fprintf(stderr, "format_matrix: cannot open %s\n", test->file);
        free(reference);
        return 1;
    }
    if (reference == NULL) {
        fprintf(stderr, "format_matrix: cannot open %s\n", test->reference);
        free(data);
        return 1;
    }
    memset(&image, 0, sizeof(image));
    rc = qwimage_pixels_decode(data, data_size, &image);
    free(data);
    if (rc != 0) {
        fprintf(stderr, "format_matrix: %s decode failed rc=%d\n", test->file,
                rc);
        free(reference);
        return 1;
    }
    if (image.width != test->width || image.height != test->height) {
        fprintf(stderr, "format_matrix: %s is %ux%u, expected %ux%u\n",
                test->file, image.width, image.height, test->width,
                test->height);
        qwimage_pixels_release(&image);
        free(reference);
        return 1;
    }
    pixels = (size_t)test->width * test->height;
    if (reference_size != pixels * 3u) {
        fprintf(stderr, "format_matrix: %s reference size mismatch\n",
                test->reference);
        qwimage_pixels_release(&image);
        free(reference);
        return 1;
    }
    for (index = 0; index < pixels; index++) {
        size_t y = index / test->width;
        size_t x = index % test->width;
        const unsigned char *row = image.pixels + y * image.stride;
        unsigned char r;
        unsigned char g;
        unsigned char b;
        if (image.format == QWIMAGE_PIXEL_GRAY8) {
            r = g = b = row[x];
        } else {
            r = row[x * 3u];
            g = row[x * 3u + 1u];
            b = row[x * 3u + 2u];
        }
        if (abs((int)r - (int)reference[index * 3u]) > (int)test->tolerance ||
            abs((int)g - (int)reference[index * 3u + 1u]) >
                (int)test->tolerance ||
            abs((int)b - (int)reference[index * 3u + 2u]) >
                (int)test->tolerance) {
            fprintf(stderr,
                    "format_matrix: %s pixel (%zu,%zu) is %u,%u,%u expected "
                    "%u,%u,%u\n",
                    test->file, x, y, r, g, b, reference[index * 3u],
                    reference[index * 3u + 1u], reference[index * 3u + 2u]);
            qwimage_pixels_release(&image);
            free(reference);
            return 1;
        }
    }
    qwimage_pixels_release(&image);
    free(reference);
    return 0;
}


/* Truncated inputs must fail cleanly (no crash, non-OK status). */
static int check_truncated(const char *file)
{
    static const unsigned fractions[] = { 1u, 2u, 3u, 1u };
    static const unsigned divisors[] = { 4u, 3u, 4u, 8u };
    size_t data_size = 0;
    unsigned char *data = read_file(file, &data_size);
    size_t index;
    int failures = 0;
    if (data == NULL) {
        fprintf(stderr, "format_matrix: cannot open %s\n", file);
        return 1;
    }
    for (index = 0; index < sizeof(fractions) / sizeof(fractions[0]); ++index) {
        size_t cut = data_size * fractions[index] / divisors[index];
        QwImagePixels image;
        int rc;
        if (cut >= data_size) cut = data_size - 1u;
        memset(&image, 0, sizeof(image));
        rc = qwimage_pixels_decode(data, cut, &image);
        if (rc == 0) {
            qwimage_pixels_release(&image);
            fprintf(stderr, "format_matrix: %s truncated to %zu bytes decoded\n",
                    file, cut);
            ++failures;
            continue;
        }
        qwimage_pixels_release(&image);
    }
    free(data);
    return failures;
}

int main(void) {
    size_t i;
    int failures = 0;
    for (i = 0; i < sizeof(format_cases) / sizeof(format_cases[0]); i++) {
        failures += check_case(&format_cases[i]);
    }
    failures += check_truncated("avif_plain_32x24.avif");
    failures += check_truncated("jxl_lossless_32x24.jxl");
    failures += check_truncated("jxl_lossless_32x24_jxlc.jxl");
    failures += check_truncated("heic_intra_32x24.heic");
    failures += check_truncated("heic_rows_128x96.heic");
    if (failures != 0) {
        fprintf(stderr, "format_matrix: %d case(s) failed\n", failures);
        return 1;
    }
    puts("format_matrix: ok");
    return 0;
}
