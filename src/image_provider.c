#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/core/core.h"
#include "quirewise/image/image.h"

#include "image_reader.h"

/* --------------------------------------------------------------- formats --- */

static const char *const qw_image_formats[] = {
    "png", "jpg", "bmp", "tiff", "gif", "webp", "jp2",
    "psd", "tga", "qoi", "ppm", "hdr", "sgi", "pcx", "dcm", "ico",
    "dds", "pfm", "ras", "wbmp", "xbm", "xpm", "pam", "pnm", "cur", "mng",
    "psb", "miff", "exr", "jng", "fits", "cal", "vicar", "dpx",
    "avs", "mtv", "dib", "palm", "xwd", "sixel", "imtxt", "viff", "otb",
    "mat", "ff", "dcx", "apng", "aai", "wpg", "xv", "cin", "ipl",
    "pgx", "pdb",
    "vips",
    "sf3", "art", "pict", "fl32",
    "avif", "heic", "jxl"};

static const QwExtension qw_image_extensions[] = {
    {".png", "png"},  {".jpg", "jpg"},   {".jpeg", "jpg"},
    {".jpe", "jpg"},  {".bmp", "bmp"},   {".dib", "dib"},
    {".tif", "tiff"}, {".tiff", "tiff"}, {".gif", "gif"},
    {".webp", "webp"},{".jp2", "jp2"},   {".j2k", "jp2"},
    {".psd", "psd"},  {".psb", "psb"},  {".tga", "tga"},   {".qoi", "qoi"},
    {".ppm", "ppm"},  {".hdr", "hdr"},   {".sgi", "sgi"},
    {".pcx", "pcx"},  {".dcm", "dcm"},   {".ico", "ico"},
    {".dds", "dds"},  {".pfm", "pfm"},   {".ras", "ras"},
    {".sun", "ras"},  {".wbmp", "wbmp"}, {".xbm", "xbm"},
    {".xpm", "xpm"},
    {".pam", "pam"},  {".pbm", "pnm"},   {".pgm", "pnm"},
    {".pnm", "pnm"},  {".cur", "cur"},   {".mng", "mng"},
    {".miff", "miff"},   {".exr", "exr"},  {".jng", "jng"},
    {".fits", "fits"}, {".fit", "fits"}, {".fts", "fits"},
    {".cal", "cal"}, {".cals", "cal"}, {".vic", "vicar"},
    {".vicar", "vicar"}, {".ff", "ff"}, {".dcx", "dcx"},
    {".apng", "apng"}, {".aai", "aai"}, {".wpg", "wpg"},
    {".palm", "palm"}, {".pdb", "pdb"}, {".xv", "xv"}, {".cin", "cin"},
    {".ipl", "ipl"}, {".pgx", "pgx"},
    {".vips", "vips"},
    {".sf3", "sf3"}, {".art", "art"}, {".pict", "pict"}, {".pct", "pict"},
    {".fl32", "fl32"},
    {".avif", "avif"}, {".heic", "heic"}, {".heif", "heic"}, {".hif", "heic"},
    {".jxl", "jxl"}};

static const char *const qw_image_targets[] = {
    "png", "bmp", "tiff", "jpg", "webp", "tga",
    "qoi", "ppm", "gif", "hdr", "sgi", "pcx", "pam", "mtv", "avs", "dds",
    "ff", "aai", "ras", "miff"};

/* ----------------------------------------------------------------- magic --- */

static const uint8_t qw_magic_png[] = {0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au,
                                       0x1Au, 0x0Au};
static const uint8_t qw_magic_dcx[] = {0xB1u, 0x68u, 0xDEu, 0x3Au};
static const uint8_t qw_magic_wpg[] = {0xFFu, 'W', 'P', 'C'};
static const uint8_t qw_magic_xv[] = {0xABu, 0x01u};
static const uint8_t qw_magic_pgx[] = {'P', 'G', ' '};
static const uint8_t qw_magic_ipl[] = {'i', 'i', 'i', 'i'};
static const uint8_t qw_magic_cin[] = {0x80u, 0x2Au, 0x5Fu, 0xD7u};
/* vIMG records sit at offset 60, so the magic probe matches there. */
static const uint8_t qw_magic_pdb[] = {'v', 'I', 'M', 'G'};
static const uint8_t qw_magic_vips[] = {0x08u, 0xF2u, 0xA6u, 0xB6u};
static const uint8_t qw_magic_sf3[] = {0x81u, 'S', 'F', '3', 0x00u, 0xE0u,
                                       0xD0u, 0x0Du, 0x0Au, 0x0Au, 0x03u};
static const uint8_t qw_magic_fl32[] = {'F', 'L', '3', '2'};
static const uint8_t qw_magic_jpg[] = {0xFFu, 0xD8u, 0xFFu};
static const uint8_t qw_magic_gif[] = {'G', 'I', 'F', '8'};
static const uint8_t qw_magic_bmp[] = {'B', 'M'};
static const uint8_t qw_magic_tiff_le[] = {'I', 'I', 0x2Au, 0x00u};
static const uint8_t qw_magic_tiff_be[] = {'M', 'M', 0x00u, 0x2Au};
static const uint8_t qw_magic_webp[] = {'W', 'E', 'B', 'P'};
static const uint8_t qw_magic_jp2[] = {0x6Au, 0x50u, 0x20u, 0x20u,
                                       0x0Du, 0x0Au, 0x87u, 0x0Au};
static const uint8_t qw_magic_psd[] = {'8', 'B', 'P', 'S'};
static const uint8_t qw_magic_qoi[] = {'q', 'o', 'i', 'f'};
static const uint8_t qw_magic_hdr[] = {'#', '?', 'R', 'A', 'D'};
static const uint8_t qw_magic_dcm[] = {'D', 'I', 'C', 'M'};
static const uint8_t qw_magic_ico[] = {0x00u, 0x00u, 0x01u, 0x00u};
static const uint8_t qw_magic_cur[] = {0x00u, 0x00u, 0x02u, 0x00u};
static const uint8_t qw_magic_dds[] = {'D', 'D', 'S', ' '};
static const uint8_t qw_magic_pfm_be[] = {'P', 'F', '\n'};
static const uint8_t qw_magic_pfm_le[] = {'P', 'f', '\n'};
static const uint8_t qw_magic_ras[] = {0x59u, 0xA6u, 0x6Au, 0x95u};
static const uint8_t qw_magic_xbm[] = {'#', 'd', 'e', 'f', 'i', 'n', 'e'};
static const uint8_t qw_magic_xpm[] = {'/', '*', ' ', 'X', 'P', 'M', ' ',
                                       '*', '/'};
static const uint8_t qw_magic_pam[] = {'P', '7'};
static const uint8_t qw_magic_pnm1[] = {'P', '1'};
static const uint8_t qw_magic_pnm2[] = {'P', '2'};
static const uint8_t qw_magic_pnm3[] = {'P', '3'};
static const uint8_t qw_magic_pnm4[] = {'P', '4'};
static const uint8_t qw_magic_pnm5[] = {'P', '5'};
static const uint8_t qw_magic_pnm6[] = {'P', '6'};
static const uint8_t qw_magic_mng[] = {0x8Au, 'M', 'N', 'G',
                                       0x0Du, 0x0Au, 0x1Au, 0x0Au};
static const uint8_t qw_magic_jng[] = {0x8Bu, 'J', 'N', 'G',
                                       0x0Du, 0x0Au, 0x1Au, 0x0Au};
static const uint8_t qw_magic_fits[] = {'S', 'I', 'M', 'P', 'L', 'E', ' ', ' ', '='};
static const uint8_t qw_magic_cals[] = {'s', 'r', 'c', 'd', 'o', 'c', 'i', 'd', ':'};
static const uint8_t qw_magic_vicar[] = {'L', 'B', 'L', 'S', 'I', 'Z', 'E', '='};
static const uint8_t qw_magic_dpx_be[] = {'S', 'D', 'P', 'X'};
static const uint8_t qw_magic_dpx_le[] = {'X', 'P', 'D', 'S'};
static const uint8_t qw_magic_miff[] = {'i', 'd', '=', 'I', 'm', 'a', 'g',
                                        'e', 'M', 'a', 'g', 'i', 'c', 'k'};
static const uint8_t qw_magic_exr[] = {0x76u, 0x2Fu, 0x31u, 0x01u};
/* ISO BMFF files put the ftyp box at offset 4 and its major brand at 8. */
static const uint8_t qw_magic_ftyp_avif[] = {'f', 't', 'y', 'p', 'a', 'v',
                                             'i', 'f'};
static const uint8_t qw_magic_ftyp_avis[] = {'f', 't', 'y', 'p', 'a', 'v',
                                             'i', 's'};
static const uint8_t qw_magic_ftyp_heic[] = {'f', 't', 'y', 'p', 'h', 'e',
                                             'i', 'c'};
static const uint8_t qw_magic_ftyp_heix[] = {'f', 't', 'y', 'p', 'h', 'e',
                                             'i', 'x'};
static const uint8_t qw_magic_ftyp_hevc[] = {'f', 't', 'y', 'p', 'h', 'e',
                                             'v', 'c'};
static const uint8_t qw_magic_ftyp_hevx[] = {'f', 't', 'y', 'p', 'h', 'e',
                                             'v', 'x'};
static const uint8_t qw_magic_jxl[] = {0xFFu, 0x0Au};
static const uint8_t qw_magic_jxl_container[] = {
    0x00u, 0x00u, 0x00u, 0x0Cu, 'J',    'X',
    'L',   ' ',   0x0Du, 0x0Au, 0x87u, 0x0Au};

static const QwMagic qw_image_magic[] = {
    {qw_magic_png, sizeof(qw_magic_png), 0, "png", 100},
    {qw_magic_jpg, sizeof(qw_magic_jpg), 0, "jpg", 100},
    {qw_magic_gif, sizeof(qw_magic_gif), 0, "gif", 90},
    {qw_magic_bmp, sizeof(qw_magic_bmp), 0, "bmp", 90},
    {qw_magic_tiff_le, sizeof(qw_magic_tiff_le), 0, "tiff", 95},
    {qw_magic_tiff_be, sizeof(qw_magic_tiff_be), 0, "tiff", 95},
    {qw_magic_webp, sizeof(qw_magic_webp), 8, "webp", 95},
    {qw_magic_jp2, sizeof(qw_magic_jp2), 4, "jp2", 95},
    {qw_magic_psd, sizeof(qw_magic_psd), 0, "psd", 95},
    {qw_magic_qoi, sizeof(qw_magic_qoi), 0, "qoi", 95},
    {qw_magic_hdr, sizeof(qw_magic_hdr), 0, "hdr", 80},
    {qw_magic_dcm, sizeof(qw_magic_dcm), 128, "dcm", 95},
    {qw_magic_ico, sizeof(qw_magic_ico), 0, "ico", 80},
    {qw_magic_cur, sizeof(qw_magic_cur), 0, "cur", 80},
    {qw_magic_dds, sizeof(qw_magic_dds), 0, "dds", 95},
    {qw_magic_pfm_be, sizeof(qw_magic_pfm_be), 0, "pfm", 85},
    {qw_magic_pfm_le, sizeof(qw_magic_pfm_le), 0, "pfm", 85},
    {qw_magic_ras, sizeof(qw_magic_ras), 0, "ras", 95},
    {qw_magic_xbm, sizeof(qw_magic_xbm), 0, "xbm", 70},
    {qw_magic_xpm, sizeof(qw_magic_xpm), 0, "xpm", 80},
    {qw_magic_pam, sizeof(qw_magic_pam), 0, "pam", 80},
    {qw_magic_pnm1, sizeof(qw_magic_pnm1), 0, "pnm", 75},
    {qw_magic_pnm2, sizeof(qw_magic_pnm2), 0, "pnm", 75},
    {qw_magic_pnm3, sizeof(qw_magic_pnm3), 0, "pnm", 75},
    {qw_magic_pnm4, sizeof(qw_magic_pnm4), 0, "pnm", 75},
    {qw_magic_pnm5, sizeof(qw_magic_pnm5), 0, "pnm", 75},
    {qw_magic_pnm6, sizeof(qw_magic_pnm6), 0, "pnm", 75},
    {qw_magic_mng, sizeof(qw_magic_mng), 0, "mng", 95},
    {qw_magic_jng, sizeof(qw_magic_jng), 0, "jng", 96},
    {qw_magic_fits, sizeof(qw_magic_fits), 0, "fits", 90},
    {qw_magic_cals, sizeof(qw_magic_cals), 0, "cal", 90},
    {qw_magic_vicar, sizeof(qw_magic_vicar), 0, "vicar", 90},
    {qw_magic_dpx_be, sizeof(qw_magic_dpx_be), 0, "dpx", 88},
    {qw_magic_dpx_le, sizeof(qw_magic_dpx_le), 0, "dpx", 88},
    {qw_magic_miff, sizeof(qw_magic_miff), 0, "miff", 90},
    {qw_magic_exr, sizeof(qw_magic_exr), 0, "exr", 95},
    {qw_magic_dcx, sizeof(qw_magic_dcx), 0, "dcx", 96},
    {qw_magic_wpg, sizeof(qw_magic_wpg), 0, "wpg", 97},
    {qw_magic_xv, sizeof(qw_magic_xv), 0, "xv", 98},
    {qw_magic_cin, sizeof(qw_magic_cin), 0, "cin", 98},
    {qw_magic_pdb, sizeof(qw_magic_pdb), 0, "pdb", 97},
    {qw_magic_ipl, sizeof(qw_magic_ipl), 0, "ipl", 99},
    {qw_magic_pgx, sizeof(qw_magic_pgx), 0, "pgx", 99},
    {qw_magic_vips, sizeof(qw_magic_vips), 0, "vips", 100},
    {qw_magic_sf3, sizeof(qw_magic_sf3), 0, "sf3", 101},
    {qw_magic_fl32, sizeof(qw_magic_fl32), 0, "fl32", 102},
    {qw_magic_ftyp_avif, sizeof(qw_magic_ftyp_avif), 4, "avif", 97},
    {qw_magic_ftyp_avis, sizeof(qw_magic_ftyp_avis), 4, "avif", 97},
    {qw_magic_ftyp_heic, sizeof(qw_magic_ftyp_heic), 4, "heic", 97},
    {qw_magic_ftyp_heix, sizeof(qw_magic_ftyp_heix), 4, "heic", 97},
    {qw_magic_ftyp_hevc, sizeof(qw_magic_ftyp_hevc), 4, "heic", 97},
    {qw_magic_ftyp_hevx, sizeof(qw_magic_ftyp_hevx), 4, "heic", 97},
    {qw_magic_jxl, sizeof(qw_magic_jxl), 0, "jxl", 98},
    {qw_magic_jxl_container, sizeof(qw_magic_jxl_container), 0, "jxl", 99}};

/* ---------------------------------------------------------------- helpers --- */

static const char *qw_image_mime(const char *format) {
    if (format == NULL) {
        return "application/octet-stream";
    }
    if (strcmp(format, "png") == 0) {
        return "image/png";
    }
    if (strcmp(format, "jpg") == 0 || strcmp(format, "jpeg") == 0) {
        return "image/jpeg";
    }
    if (strcmp(format, "bmp") == 0) {
        return "image/bmp";
    }
    if (strcmp(format, "tiff") == 0 || strcmp(format, "tif") == 0) {
        return "image/tiff";
    }
    if (strcmp(format, "gif") == 0) {
        return "image/gif";
    }
    if (strcmp(format, "webp") == 0) {
        return "image/webp";
    }
    if (strcmp(format, "jp2") == 0) {
        return "image/jp2";
    }
    if (strcmp(format, "psd") == 0 || strcmp(format, "psb") == 0) {
        return "image/vnd.adobe.photoshop";
    }
    if (strcmp(format, "tga") == 0) {
        return "image/x-tga";
    }
    if (strcmp(format, "qoi") == 0) {
        return "image/qoi";
    }
    if (strcmp(format, "ppm") == 0 || strcmp(format, "pnm") == 0) {
        return "image/x-portable-pixmap";
    }
    if (strcmp(format, "hdr") == 0) {
        return "image/vnd.radiance";
    }
    if (strcmp(format, "sgi") == 0) {
        return "image/x-sgi";
    }
    if (strcmp(format, "pcx") == 0) {
        return "image/x-pcx";
    }
    if (strcmp(format, "dcm") == 0) {
        return "application/dicom";
    }
    if (strcmp(format, "ico") == 0 || strcmp(format, "cur") == 0) {
        return "image/x-icon";
    }
    if (strcmp(format, "dds") == 0) {
        return "image/vnd-ms.dds";
    }
    if (strcmp(format, "pfm") == 0) {
        return "image/x-portable-floatmap";
    }
    if (strcmp(format, "ras") == 0) {
        return "image/x-cmu-raster";
    }
    if (strcmp(format, "wbmp") == 0) {
        return "image/vnd.wap.wbmp";
    }
    if (strcmp(format, "ff") == 0) {
        return "image/x-farbfeld";
    }
    if (strcmp(format, "dcx") == 0) {
        return "image/x-dcx";
    }
    if (strcmp(format, "apng") == 0) {
        return "image/apng";
    }
    if (strcmp(format, "aai") == 0) {
        return "image/x-aai";
    }
    if (strcmp(format, "wpg") == 0) {
        return "image/x-wpg";
    }
    if (strcmp(format, "xv") == 0) {
        return "image/x-xv";
    }
    if (strcmp(format, "pdb") == 0) {
        return "image/x-pdb";
    }
    if (strcmp(format, "cin") == 0) {
        return "image/x-cineon";
    }
    if (strcmp(format, "ipl") == 0) {
        return "image/x-ipl";
    }
    if (strcmp(format, "pgx") == 0) {
        return "image/x-pgx";
    }
    if (strcmp(format, "vips") == 0) {
        return "image/x-vips";
    }
    if (strcmp(format, "sf3") == 0) {
        return "image/x.sf3";
    }
    if (strcmp(format, "art") == 0) {
        return "image/x-art";
    }
    if (strcmp(format, "pict") == 0) {
        return "image/x-pict";
    }
    if (strcmp(format, "fl32") == 0) {
        return "image/x-fl32";
    }
    if (strcmp(format, "xbm") == 0) {
        return "image/x-xbitmap";
    }
    if (strcmp(format, "xpm") == 0) {
        return "image/x-xpixmap";
    }
    if (strcmp(format, "pam") == 0) {
        return "image/x-portable-arbitrarymap";
    }
    if (strcmp(format, "pnm") == 0) {
        return "image/x-portable-anymap";
    }
    if (strcmp(format, "mng") == 0) {
        return "image/x-mng";
    }
    if (strcmp(format, "jng") == 0) {
        return "image/x-jng";
    }
    if (strcmp(format, "fits") == 0) {
        return "image/fits";
    }
    if (strcmp(format, "cal") == 0) {
        return "image/x-cals";
    }
    if (strcmp(format, "vicar") == 0) {
        return "image/x-vicar";
    }
    if (strcmp(format, "dpx") == 0) {
        return "image/x-dpx";
    }
    if (strcmp(format, "avs") == 0) {
        return "image/x-avs";
    }
    if (strcmp(format, "mtv") == 0) {
        return "image/x-mtv";
    }
    if (strcmp(format, "dib") == 0) {
        return "image/x-dib";
    }
    if (strcmp(format, "palm") == 0) {
        return "image/x-palm";
    }
    if (strcmp(format, "xwd") == 0) {
        return "image/x-xwd";
    }
    if (strcmp(format, "viff") == 0) {
        return "image/x-viff";
    }
    if (strcmp(format, "otb") == 0) {
        return "image/x-otb";
    }
    if (strcmp(format, "mat") == 0) {
        return "application/x-matlab-data";
    }
    if (strcmp(format, "sixel") == 0) {
        return "image/x-sixel";
    }
    if (strcmp(format, "imtxt") == 0) {
        return "image/x-im-txt";
    }
    if (strcmp(format, "miff") == 0) {
        return "image/x-miff";
    }
    if (strcmp(format, "exr") == 0) {
        return "image/x-exr";
    }
    if (strcmp(format, "avif") == 0) {
        return "image/avif";
    }
    if (strcmp(format, "heic") == 0 || strcmp(format, "heif") == 0) {
        return "image/heic";
    }
    if (strcmp(format, "jxl") == 0) {
        return "image/jxl";
    }
    return "application/octet-stream";
}

static const char *qw_image_basename(const char *path) {
    const char *slash;
    const char *backslash;
    const char *base;
    if (path == NULL) {
        return "image";
    }
    slash = strrchr(path, '/');
    backslash = strrchr(path, '\\');
    base = path;
    if (slash != NULL && slash + 1 > base) {
        base = slash + 1;
    }
    if (backslash != NULL && backslash + 1 > base) {
        base = backslash + 1;
    }
    return base[0] != '\0' ? base : "image";
}

static int qw_image_status_to_core(int reader_status, QwReport *report,
                                   const char *code) {
    QwStatus status;
    switch (reader_status) {
    case QWIMAGE_READER_ERR_INVALID_ARGUMENT:
        status = QW_STATUS_ERR_INVALID_ARGUMENT;
        break;
    case QWIMAGE_READER_ERR_OUT_OF_MEMORY:
        status = QW_STATUS_ERR_OUT_OF_MEMORY;
        break;
    case QWIMAGE_READER_ERR_IO:
        status = QW_STATUS_ERR_IO;
        break;
    case QWIMAGE_READER_ERR_FORMAT:
        status = QW_STATUS_ERR_FORMAT;
        break;
    case QWIMAGE_READER_ERR_RESOURCE_LIMIT:
        status = QW_STATUS_ERR_RESOURCE_LIMIT;
        break;
    case QWIMAGE_READER_ERR_EXTERNAL_DECODER_REQUIRED:
        status = QW_STATUS_ERR_EXTERNAL_DECODER_REQUIRED;
        break;
    case QWIMAGE_READER_ERR_DECODE:
        status = QW_STATUS_ERR_DECODE;
        break;
    case QWIMAGE_READER_ERR_UNSUPPORTED:
        status = QW_STATUS_ERR_UNSUPPORTED;
        break;
    default:
        status = QW_STATUS_ERR_INTERNAL;
        break;
    }
    if (report != NULL) {
        qw_report_add_error(report, status, code,
                            "the image codec rejected the input");
    }
    return status;
}

/* ------------------------------------------------------------------ read --- */

static int qw_image_read(const QwProvider *provider, QwSource *source,
                         const QwReadOptions *options,
                         QwDocumentBuilder *builder, QwReport *report) {
    QwBuffer raw;
    QwLimits limits;
    QwError error;
    QwFixedPage *page;
    QwFixedBlock *block;
    QwArena *arena;
    uint8_t *copy;
    uint32_t width = 0;
    uint32_t height = 0;
    const char *format;
    const char *mime;
    const char *path;
    const char *name;
    size_t zero = 0;
    int status;

    (void)provider;

    format = options != NULL && options->format_hint != NULL
                 ? options->format_hint
                 : "img";
    path = options != NULL ? options->source_path : NULL;
    mime = qw_image_mime(format);
    name = qw_image_basename(path);

    qw_limits_init(&limits);
    if (options != NULL) {
        limits = options->limits;
    }
    qw_limits_apply_defaults(&limits);

    qw_buffer_init(&raw);
    qw_error_clear(&error);
    status = qw_source_read_all(source, &raw, &limits, &error);
    if (status != QW_STATUS_OK) {
        if (report != NULL) {
            qw_report_set_error(report, &error);
        }
        qw_buffer_free(&raw);
        return status;
    }

    status = qwimage_reader_info(raw.data, raw.size, &width, &height);
    if (status != QWIMAGE_READER_OK) {
        qw_buffer_free(&raw);
        return qw_image_status_to_core(status, report, "image/decode_failed");
    }
    if (width == 0u || height == 0u) {
        qw_buffer_free(&raw);
        if (report != NULL) {
            qw_report_add_error(report, QW_STATUS_ERR_FORMAT,
                                "image/zero_size",
                                "the image reports a zero pixel dimension");
        }
        return QW_STATUS_ERR_FORMAT;
    }

    {
        size_t page_total = 1u;
        if (qwimage_reader_page_count(raw.data, raw.size, &page_total) !=
                QWIMAGE_READER_OK) {
            page_total = 1u;
        }
        if (page_total > 1u) {
            size_t first = 0u;
            size_t last = page_total - 1u;
            size_t index;
            if (options != NULL && options->has_page_range) {
                if (options->page_first < page_total) {
                    first = options->page_first;
                } else {
                    first = page_total - 1u;
                }
                if (options->page_last != (size_t)-1 &&
                    options->page_last < page_total) {
                    last = options->page_last;
                }
                if (last < first) {
                    last = first;
                }
            }
            status = qw_document_builder_set_source(builder, format,
                                                    raw.size, path);
            if (status != QW_STATUS_OK) {
                qw_buffer_free(&raw);
                return status;
            }
            status = qw_document_builder_enable_view(builder, QW_VIEW_FIXED);
            if (status != QW_STATUS_OK) {
                qw_buffer_free(&raw);
                return status;
            }
            arena = qw_document_builder_arena(builder);
            {
                QwMetadata *metadata = qw_document_builder_metadata(builder);
                if (metadata != NULL) {
                    metadata->title = qw_arena_strdup(arena, name);
                    metadata->page_count = last - first + 1u;
                    metadata->has_page_count = 1;
                }
            }
            for (index = first; index <= last; ++index) {
                uint8_t *png = NULL;
                size_t png_size = 0u;
                uint32_t png_width = 0u;
                uint32_t png_height = 0u;
                uint8_t *png_copy;
                QwFixedPage *multi_page;
                QwFixedBlock *multi_block;
                if (qwimage_reader_page_png(raw.data, raw.size, index, &png,
                                            &png_size, &png_width,
                                            &png_height) !=
                    QWIMAGE_READER_OK) {
                    continue;
                }
                png_copy = (uint8_t *)qw_arena_alloc(arena, png_size, 1);
                if (png_copy == NULL) {
                    qwimage_reader_free_buffer(png);
                    qw_buffer_free(&raw);
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                memcpy(png_copy, png, png_size);
                qwimage_reader_free_buffer(png);
                multi_page = qw_builder_add_fixed_page(
                    builder, (double)png_width, (double)png_height, 0);
                if (multi_page == NULL) {
                    qw_buffer_free(&raw);
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                multi_block = qw_fixed_page_add_block(multi_page,
                                                      QW_FIXED_IMAGE);
                if (multi_block == NULL) {
                    qw_buffer_free(&raw);
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                multi_block->bbox.x0 = 0.0;
                multi_block->bbox.y0 = 0.0;
                multi_block->bbox.x1 = (double)png_width;
                multi_block->bbox.y1 = (double)png_height;
                multi_block->confidence = 0.99;
                multi_block->has_confidence = 1;
                multi_block->image.media_type = "image/png";
                multi_block->image.name = qw_arena_strdup(arena, name);
                multi_block->image.data = png_copy;
                multi_block->image.size = png_size;
                multi_block->image.pixel_width = png_width;
                multi_block->image.pixel_height = png_height;
                {
                    size_t zero_block = 0u;
                    status = qw_fixed_page_set_reading_order(
                        multi_page, &zero_block, 1u, 0.99, 1);
                    if (status != QW_STATUS_OK) {
                        qw_buffer_free(&raw);
                        return status;
                    }
                }
            }
            if (report != NULL) {
                QwMetrics *metrics = qw_report_metrics(report);
                metrics->bytes_read = raw.size;
                metrics->pages = last - first + 1u;
                metrics->blocks = last - first + 1u;
            }
            qw_buffer_free(&raw);
            return QW_STATUS_OK;
        }
    }
    if (options != NULL && options->has_page_range) {
        if (options->page_first != 0) {
            if (report != NULL) {
                qw_report_add_error(
                    report, QW_STATUS_ERR_UNSUPPORTED,
                    "image/page_range_unsupported",
                    "a still image has exactly one page; a page range does not apply");
            }
            return QW_STATUS_ERR_UNSUPPORTED;
        }
    }
    status = qw_document_builder_set_source(builder, format, raw.size, path);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&raw);
        return status;
    }
    status = qw_document_builder_enable_view(builder, QW_VIEW_FIXED);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&raw);
        return status;
    }

    arena = qw_document_builder_arena(builder);
    copy = (uint8_t *)qw_arena_alloc(arena, raw.size, 1);
    if (copy == NULL) {
        qw_buffer_free(&raw);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memcpy(copy, raw.data, raw.size);

    {
        QwMetadata *metadata = qw_document_builder_metadata(builder);
        if (metadata != NULL) {
            metadata->title = qw_arena_strdup(arena, name);
            metadata->page_count = 1u;
            metadata->has_page_count = 1;
        }
    }

    page = qw_builder_add_fixed_page(builder, (double)width, (double)height, 0);
    if (page == NULL) {
        qw_buffer_free(&raw);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    block = qw_fixed_page_add_block(page, QW_FIXED_IMAGE);
    if (block == NULL) {
        qw_buffer_free(&raw);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    block->bbox.x0 = 0.0;
    block->bbox.y0 = 0.0;
    block->bbox.x1 = (double)width;
    block->bbox.y1 = (double)height;
    block->confidence = 0.99;
    block->has_confidence = 1;
    block->image.media_type = qw_arena_strdup(arena, mime);
    block->image.name = qw_arena_strdup(arena, name);
    block->image.data = copy;
    block->image.size = raw.size;
    block->image.pixel_width = width;
    block->image.pixel_height = height;
    if (block->image.media_type == NULL || block->image.name == NULL) {
        qw_buffer_free(&raw);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    status = qw_fixed_page_set_reading_order(page, &zero, 1u, 0.99, 1);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&raw);
        return status;
    }

    if (report != NULL) {
        QwMetrics *metrics = qw_report_metrics(report);
        metrics->bytes_read = raw.size;
        metrics->pages = 1u;
        metrics->blocks = 1u;
    }
    qw_buffer_free(&raw);
    return QW_STATUS_OK;
}

/* ----------------------------------------------------------------- write --- */

static const QwImage *qw_image_first_figure(const QwDocument *document) {
    const QwFixedView *fixed = qw_document_fixed(document);
    size_t page_index;
    size_t block_index;
    if (fixed == NULL) {
        return NULL;
    }
    for (page_index = 0; page_index < fixed->page_count; page_index++) {
        const QwFixedPage *page = &fixed->pages[page_index];
        for (block_index = 0; block_index < page->block_count; block_index++) {
            const QwFixedBlock *block = &page->blocks[block_index];
            if (block->kind == QW_FIXED_IMAGE && block->image.data != NULL &&
                block->image.size > 0u) {
                return &block->image;
            }
        }
    }
    return NULL;
}

static int qw_image_target_supported(const char *target) {
    size_t i;
    if (target == NULL) {
        return 0;
    }
    for (i = 0; i < sizeof(qw_image_targets) / sizeof(qw_image_targets[0]);
         i++) {
        if (strcmp(qw_image_targets[i], target) == 0) {
            return 1;
        }
    }
    return 0;
}

static int qw_image_write_as(const QwDocument *document,
                             const QwWriteOptions *options, QwSink *sink,
                             QwReport *report, const char *target) {
    const QwImage *image;
    uint8_t *encoded = NULL;
    size_t encoded_size = 0u;
    int status;

    if (document == NULL || sink == NULL || target == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (options != NULL && options->profile != NULL) {
        if (report != NULL) {
            qw_report_add_error(report, QW_STATUS_ERR_UNSUPPORTED,
                                "image/profile_unsupported",
                                "image targets do not support writer profiles");
        }
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (!qw_image_target_supported(target)) {
        if (report != NULL) {
            qw_report_add_error(report, QW_STATUS_ERR_UNSUPPORTED,
                                "image/unsupported_target",
                                "the image provider cannot write this target");
        }
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    {
        const QwFixedView *fixed = qw_document_fixed(document);
        int single_covering = 0;
        if (fixed != NULL && fixed->page_count > 0u &&
            fixed->pages[0].block_count == 1u) {
            const QwFixedPage *page = &fixed->pages[0];
            const QwFixedBlock *block = &page->blocks[0];
            if (block->kind == QW_FIXED_IMAGE && block->image.data != NULL &&
                block->image.size != 0u &&
                (double)block->image.pixel_width == page->width &&
                (double)block->image.pixel_height == page->height &&
                block->bbox.x0 <= 0.5 && block->bbox.y0 <= 0.5 &&
                block->bbox.x1 >= page->width - 0.5 &&
                block->bbox.y1 >= page->height - 0.5) {
                single_covering = 1;
            }
        }
        if (fixed != NULL && fixed->page_count > 0u && !single_covering) {
            /* The page has scaled or multiple images: composite them onto a
             * white canvas at the page size. */
            const QwFixedPage *page = &fixed->pages[0];
            QwImageRasterBlock *blocks = NULL;
            size_t block_count = 0u;
            size_t index;
            uint32_t width = 0u;
            uint32_t height = 0u;
            int raster_status;
            if (page->width > 0.0 && page->height > 0.0) {
                width = (uint32_t)(page->width + 0.5);
                height = (uint32_t)(page->height + 0.5);
            }
            if (width != 0u && height != 0u &&
                page->block_count > 0u &&
                page->block_count <= SIZE_MAX / sizeof(*blocks)) {
                blocks = (QwImageRasterBlock *)malloc(
                    page->block_count * sizeof(*blocks));
            }
            if (blocks != NULL) {
                for (index = 0; index < page->block_count; ++index) {
                    const QwFixedBlock *block = &page->blocks[index];
                    if (block->kind != QW_FIXED_IMAGE ||
                        block->image.data == NULL ||
                        block->image.size == 0u) {
                        continue;
                    }
                    blocks[block_count].data = block->image.data;
                    blocks[block_count].size = block->image.size;
                    blocks[block_count].x0 = block->bbox.x0;
                    blocks[block_count].y0 = block->bbox.y0;
                    blocks[block_count].x1 = block->bbox.x1;
                    blocks[block_count].y1 = block->bbox.y1;
                    blocks[block_count].rotation = page->rotation;
                    block_count++;
                }
                if (block_count > 0u) {
                    uint8_t *raster = NULL;
                    size_t raster_size = 0u;
                    raster_status = qwimage_reader_raster(
                        target, width, height, blocks, block_count, &raster,
                        &raster_size);
                    free(blocks);
                    if (raster_status == QWIMAGE_READER_OK) {
                        status = qw_sink_write_all(sink, raster, raster_size);
                        qwimage_reader_free_buffer(raster);
                        if (status == QW_STATUS_OK && report != NULL) {
                            qw_report_metrics(report)->bytes_written =
                                raster_size;
                        }
                        return status;
                    }
                    if (report != NULL) {
                        qw_report_add_error(
                            report, QW_STATUS_ERR_DECODE,
                            "image/raster_failed",
                            "the page images could not be composited");
                    }
                    return QW_STATUS_ERR_DECODE;
                }
                free(blocks);
            }
        }
    }
    image = qw_image_first_figure(document);
    if (image == NULL) {
        if (report != NULL) {
            qw_report_add_error(report, QW_STATUS_ERR_UNSUPPORTED,
                                "image/no_image_block",
                                "the document has no Fixed image block to encode");
        }
        return QW_STATUS_ERR_UNSUPPORTED;
    }

    if (image->media_type != NULL &&
        strcmp(image->media_type, qw_image_mime(target)) == 0) {
        status = qw_sink_write_all(sink, image->data, image->size);
        if (status == QW_STATUS_OK && report != NULL) {
            qw_report_metrics(report)->bytes_written = image->size;
        }
        return status;
    }

    status = qwimage_reader_transcode(image->data, image->size, target,
                                      &encoded, &encoded_size);
    if (status != QWIMAGE_READER_OK) {
        return qw_image_status_to_core(status, report,
                                       "image/transcode_failed");
    }
    status = qw_sink_write_all(sink, encoded, encoded_size);
    qwimage_reader_free_buffer(encoded);
    if (status == QW_STATUS_OK && report != NULL) {
        qw_report_metrics(report)->bytes_written = encoded_size;
    }
    return status;
}

#define QW_IMAGE_WRITE_PROVIDER(name, target_id, target_text)                 \
    static const char *const qw_image_##name##_formats[] = {target_text};     \
    static const char *const qw_image_##name##_targets[] = {target_text};     \
    static int qw_image_write_##name(const QwProvider *provider,             \
                                     const QwDocument *document,              \
                                     const QwWriteOptions *options,           \
                                     QwSink *sink, QwReport *report) {        \
        (void)provider;                                                       \
        return qw_image_write_as(document, options, sink, report,             \
                                 target_text);                                \
    }                                                                         \
    static const QwProvider qw_image_##name##_provider = {                    \
        "image-" target_id, "1", qw_image_##name##_formats, 1, NULL, 0,       \
        {0, QW_TIER_T3, QW_QUALITY_C, 0, NULL},                               \
        {qw_image_##name##_targets, 1, QW_VIEW_MASK(QW_VIEW_FIXED),           \
         QW_VIEW_MASK(QW_VIEW_FIXED),                                         \
         QW_FEATURE_IMAGE | QW_FEATURE_METADATA, QW_TIER_T2, QW_QUALITY_B,    \
         qw_image_write_##name},                                              \
        {0, 0, 0, 0, 0, 0, 0},                                                \
        {"conformance/image", NULL, 0, "reports/image.json"}, NULL, 0};

QW_IMAGE_WRITE_PROVIDER(png, "png", "png")
QW_IMAGE_WRITE_PROVIDER(bmp, "bmp", "bmp")
QW_IMAGE_WRITE_PROVIDER(tiff, "tiff", "tiff")
QW_IMAGE_WRITE_PROVIDER(jpg, "jpg", "jpg")
QW_IMAGE_WRITE_PROVIDER(webp, "webp", "webp")
QW_IMAGE_WRITE_PROVIDER(tga, "tga", "tga")
QW_IMAGE_WRITE_PROVIDER(qoi, "qoi", "qoi")
QW_IMAGE_WRITE_PROVIDER(ppm, "ppm", "ppm")
QW_IMAGE_WRITE_PROVIDER(gif, "gif", "gif")
QW_IMAGE_WRITE_PROVIDER(hdr, "hdr", "hdr")
QW_IMAGE_WRITE_PROVIDER(sgi, "sgi", "sgi")
QW_IMAGE_WRITE_PROVIDER(pcx, "pcx", "pcx")
QW_IMAGE_WRITE_PROVIDER(pam, "pam", "pam")
QW_IMAGE_WRITE_PROVIDER(mtv, "mtv", "mtv")
QW_IMAGE_WRITE_PROVIDER(avs, "avs", "avs")
QW_IMAGE_WRITE_PROVIDER(dds, "dds", "dds")
QW_IMAGE_WRITE_PROVIDER(ff, "ff", "ff")
QW_IMAGE_WRITE_PROVIDER(aai, "aai", "aai")
QW_IMAGE_WRITE_PROVIDER(ras, "ras", "ras")
QW_IMAGE_WRITE_PROVIDER(miff, "miff", "miff")

/* -------------------------------------------------------------- provider --- */

static const QwProvider qw_image_provider_descriptor = {
    "image",
    "1",
    qw_image_formats,
    sizeof(qw_image_formats) / sizeof(qw_image_formats[0]),
    qw_image_extensions,
    sizeof(qw_image_extensions) / sizeof(qw_image_extensions[0]),
    {QW_VIEW_MASK(QW_VIEW_FIXED), QW_TIER_T2, QW_QUALITY_B, 0, qw_image_read},
    {NULL, 0, QW_VIEW_MASK(QW_VIEW_FIXED), QW_VIEW_MASK(QW_VIEW_FIXED), 0,
     QW_TIER_T3, QW_QUALITY_C, NULL},
    {0, 0, 0, 0, 0, 0, 0},
    {"conformance/image", NULL, 0, "reports/image.json"},
    qw_image_magic,
    sizeof(qw_image_magic) / sizeof(qw_image_magic[0])};

static const QwProvider *const qw_image_write_providers[] = {
    &qw_image_png_provider,
    &qw_image_bmp_provider,
    &qw_image_tiff_provider,
    &qw_image_jpg_provider,
    &qw_image_webp_provider,
    &qw_image_tga_provider,
    &qw_image_qoi_provider,
    &qw_image_ppm_provider,
    &qw_image_gif_provider,
    &qw_image_hdr_provider,
    &qw_image_sgi_provider,
    &qw_image_pcx_provider,
    &qw_image_pam_provider,
    &qw_image_mtv_provider,
    &qw_image_avs_provider,
    &qw_image_dds_provider,
    &qw_image_ff_provider,
    &qw_image_aai_provider,
    &qw_image_ras_provider,
    &qw_image_miff_provider};

const QwProvider *quirewise_image_provider(void) {
    return &qw_image_provider_descriptor;
}

QwStatus quirewise_image_register(QwError *error) {
    size_t i;
    int status = qw_registry_register(&qw_image_provider_descriptor, error);
    if (status != QW_STATUS_OK) {
        return status;
    }
    for (i = 0; i < sizeof(qw_image_write_providers) /
                        sizeof(qw_image_write_providers[0]);
         i++) {
        status = qw_registry_register(qw_image_write_providers[i], error);
        if (status != QW_STATUS_OK) {
            return status;
        }
    }
    return QW_STATUS_OK;
}



