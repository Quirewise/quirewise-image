/*
 * Image format registry: the single source of truth for the provider's
 * readable formats, filename extensions, content-signature rules, write
 * targets, MIME types and the ordered read-codec table.
 *
 * The tables below intentionally mirror the capability matrix documented in
 * docs/capabilities.md. Only formats listed in QW_IMAGE_FORMAT_TABLE are
 * advertised by the provider; the experimental decoders and the probe-only RAW
 * recogniser stay out of that list and are reachable only through the decode
 * dispatcher. See docs/source-layout.md for the module boundaries.
 */

#include "image_registry.h"

#include <string.h>

#include "adapters.h"
#include "core/byte_utils.h"
#include "image_internal.h"

/* ------------------------------------------------------------ formats ---- */

#define QW_IMAGE_FORMAT_TABLE(X)                                               \
    X("png", "image/png")                                                      \
    X("jpg", "image/jpeg")                                                     \
    X("bmp", "image/bmp")                                                      \
    X("tiff", "image/tiff")                                                    \
    X("gif", "image/gif")                                                      \
    X("webp", "image/webp")                                                    \
    X("jp2", "image/jp2")                                                      \
    X("psd", "image/vnd.adobe.photoshop")                                      \
    X("tga", "image/x-tga")                                                    \
    X("qoi", "image/qoi")                                                      \
    X("ppm", "image/x-portable-pixmap")                                        \
    X("hdr", "image/vnd.radiance")                                             \
    X("sgi", "image/x-sgi")                                                    \
    X("pcx", "image/x-pcx")                                                    \
    X("dcm", "application/dicom")                                              \
    X("ico", "image/x-icon")                                                   \
    X("dds", "image/vnd-ms.dds")                                               \
    X("pfm", "image/x-portable-floatmap")                                      \
    X("ras", "image/x-cmu-raster")                                             \
    X("wbmp", "image/vnd.wap.wbmp")                                            \
    X("xbm", "image/x-xbitmap")                                                \
    X("xpm", "image/x-xpixmap")                                                \
    X("pam", "image/x-portable-arbitrarymap")                                  \
    X("pnm", "image/x-portable-pixmap")                                        \
    X("cur", "image/x-icon")                                                   \
    X("mng", "image/x-mng")                                                    \
    X("psb", "image/vnd.adobe.photoshop")                                      \
    X("miff", "image/x-miff")                                                  \
    X("exr", "image/x-exr")                                                    \
    X("jng", "image/x-jng")                                                    \
    X("fits", "image/fits")                                                    \
    X("cal", "image/x-cals")                                                   \
    X("vicar", "image/x-vicar")                                                \
    X("dpx", "image/x-dpx")                                                    \
    X("avs", "image/x-avs")                                                    \
    X("mtv", "image/x-mtv")                                                    \
    X("dib", "image/x-dib")                                                    \
    X("palm", "image/x-palm")                                                  \
    X("xwd", "image/x-xwd")                                                    \
    X("sixel", "image/x-sixel")                                                \
    X("imtxt", "image/x-im-txt")                                               \
    X("viff", "image/x-viff")                                                  \
    X("otb", "image/x-otb")                                                    \
    X("mat", "application/x-matlab-data")                                      \
    X("ff", "image/x-farbfeld")                                                \
    X("dcx", "image/x-dcx")                                                    \
    X("apng", "image/apng")                                                    \
    X("aai", "image/x-aai")                                                    \
    X("wpg", "image/x-wpg")                                                    \
    X("xv", "image/x-xv")                                                      \
    X("cin", "image/x-cineon")                                                 \
    X("ipl", "image/x-ipl")                                                    \
    X("pgx", "image/x-pgx")                                                    \
    X("pdb", "image/x-pdb")                                                    \
    X("vips", "image/x-vips")                                                  \
    X("sf3", "image/x.sf3")                                                    \
    X("art", "image/x-art")                                                    \
    X("pict", "image/x-pict")                                                  \
    X("fl32", "image/x-fl32")                                                  \
    X("avif", "image/avif")                                                    \
    X("heic", "image/heic")                                                    \
    X("jxl", "image/jxl")

typedef struct QwImageFormatMime {
    const char *id;
    const char *mime;
} QwImageFormatMime;

const char *const qw_image_registry_formats[] = {
#define QW_IMAGE_FORMAT_ENTRY(id, mime) id,
    QW_IMAGE_FORMAT_TABLE(QW_IMAGE_FORMAT_ENTRY)
#undef QW_IMAGE_FORMAT_ENTRY
};

static const QwImageFormatMime qw_image_mime_table[] = {
#define QW_IMAGE_MIME_ENTRY(id, mime) {id, mime},
    QW_IMAGE_FORMAT_TABLE(QW_IMAGE_MIME_ENTRY)
#undef QW_IMAGE_MIME_ENTRY
};
_Static_assert(sizeof(qw_image_registry_formats) /
                       sizeof(qw_image_registry_formats[0]) ==
                   QWIMAGE_REGISTRY_FORMAT_COUNT,
               "format table count mismatch");

/* ------------------------------------------------------------- targets --- */

const char *const qw_image_registry_targets[] = {
    "png", "bmp", "tiff", "jpg", "webp", "tga", "qoi", "ppm", "gif", "hdr",
    "sgi", "pcx", "pam", "mtv", "avs", "dds", "ff", "aai", "ras", "miff",
    "avif", "heic"};

typedef struct QwImageTargetFormat {
    const char *target;
    int format; /* QwImageEncodeFormat */
} QwImageTargetFormat;

static const QwImageTargetFormat qw_image_target_formats[] = {
    {"png", QWIMAGE_ENCODE_PNG},      {"bmp", QWIMAGE_ENCODE_BMP},
    {"tiff", QWIMAGE_ENCODE_TIFF},    {"tif", QWIMAGE_ENCODE_TIFF},
    {"jpg", QWIMAGE_ENCODE_JPEG},     {"jpeg", QWIMAGE_ENCODE_JPEG},
    {"webp", QWIMAGE_ENCODE_WEBP},    {"tga", QWIMAGE_ENCODE_TGA},
    {"qoi", QWIMAGE_ENCODE_QOI},      {"ppm", QWIMAGE_ENCODE_PPM},
    {"pnm", QWIMAGE_ENCODE_PPM},      {"gif", QWIMAGE_ENCODE_GIF},
    {"hdr", QWIMAGE_ENCODE_HDR},      {"sgi", QWIMAGE_ENCODE_SGI},
    {"pcx", QWIMAGE_ENCODE_PCX},      {"pam", QWIMAGE_ENCODE_PAM},
    {"mtv", QWIMAGE_ENCODE_MTV},      {"avs", QWIMAGE_ENCODE_AVS},
    {"dds", QWIMAGE_ENCODE_DDS},      {"ff", QWIMAGE_ENCODE_FARBFELD},
    {"farbfeld", QWIMAGE_ENCODE_FARBFELD},
    {"aai", QWIMAGE_ENCODE_AAI},      {"ras", QWIMAGE_ENCODE_RAS},
    {"sun", QWIMAGE_ENCODE_RAS},      {"miff", QWIMAGE_ENCODE_MIFF},
    {"avif", QWIMAGE_ENCODE_AVIF},    {"heic", QWIMAGE_ENCODE_HEIC}};
_Static_assert(sizeof(qw_image_registry_targets) /
                       sizeof(qw_image_registry_targets[0]) ==
                   QWIMAGE_REGISTRY_TARGET_COUNT,
               "target table count mismatch");

/* --------------------------------------------------------- extensions --- */

const QwExtension qw_image_registry_extensions[] = {
    {".png", "png"},    {".jpg", "jpg"},    {".jpeg", "jpg"},
    {".jpe", "jpg"},    {".bmp", "bmp"},    {".dib", "dib"},
    {".tif", "tiff"},   {".tiff", "tiff"},  {".gif", "gif"},
    {".webp", "webp"},  {".jp2", "jp2"},    {".j2k", "jp2"},
    {".j2c", "jp2"},    {".jpf", "jp2"},    {".jpx", "jp2"},
    {".psd", "psd"},    {".psb", "psb"},    {".tga", "tga"},
    {".qoi", "qoi"},    {".ppm", "ppm"},    {".hdr", "hdr"},
    {".sgi", "sgi"},    {".pcx", "pcx"},    {".dcm", "dcm"},
    {".dicom", "dcm"},  {".ico", "ico"},    {".dds", "dds"},
    {".pfm", "pfm"},    {".ras", "ras"},    {".sun", "ras"},
    {".wbmp", "wbmp"},  {".xbm", "xbm"},    {".xpm", "xpm"},
    {".pam", "pam"},    {".pbm", "pnm"},    {".pgm", "pnm"},
    {".pnm", "pnm"},    {".cur", "cur"},    {".mng", "mng"},
    {".miff", "miff"},  {".exr", "exr"},    {".jng", "jng"},
    {".fits", "fits"},  {".fit", "fits"},   {".fts", "fits"},
    {".cal", "cal"},    {".cals", "cal"},   {".vic", "vicar"},
    {".vicar", "vicar"},{".ff", "ff"},      {".farbfeld", "ff"},
    {".dcx", "dcx"},    {".apng", "apng"},  {".aai", "aai"},
    {".wpg", "wpg"},    {".palm", "palm"},  {".pdb", "pdb"},
    {".xv", "xv"},      {".cin", "cin"},    {".ipl", "ipl"},
    {".pgx", "pgx"},    {".vips", "vips"},  {".sf3", "sf3"},
    {".art", "art"},    {".pict", "pict"},  {".pct", "pict"},
    {".fl32", "fl32"},  {".avs", "avs"},    {".mtv", "mtv"},
    {".xwd", "xwd"},    {".sixel", "sixel"},{".imtxt", "imtxt"},
    {".viff", "viff"},  {".otb", "otb"},    {".mat", "mat"},
    {".avif", "avif"},  {".heic", "heic"},  {".heif", "heic"},
    {".hif", "heic"},   {".jxl", "jxl"}};
_Static_assert(sizeof(qw_image_registry_extensions) /
                       sizeof(qw_image_registry_extensions[0]) ==
                   QWIMAGE_REGISTRY_EXTENSION_COUNT,
               "extension table count mismatch");

/* -------------------------------------------------------------- magic --- */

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
/* BigTIFF shares the byte-order prefix and uses version 43 (0x2B). Without
 * these rules Core provider routing could not select the image provider for a
 * BigTIFF source without a filename or format hint (the TIFF/format-family migration). */
static const uint8_t qw_magic_bigtiff_le[] = {'I', 'I', 0x2Bu, 0x00u};
static const uint8_t qw_magic_bigtiff_be[] = {'M', 'M', 0x00u, 0x2Bu};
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
static const uint8_t qw_magic_fits[] = {'S', 'I', 'M', 'P', 'L', 'E', ' ',
                                        ' ', '='};
static const uint8_t qw_magic_cals[] = {'s', 'r', 'c', 'd', 'o', 'c', 'i',
                                        'd', ':'};
static const uint8_t qw_magic_vicar[] = {'L', 'B', 'L', 'S', 'I', 'Z', 'E',
                                         '='};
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

/* TGA has no format signature. These rules cover the common no-ID,
 * no-colormap headers (image types 2/3/9/10); they deliberately outrank the
 * 4-byte CUR signature (00 00 02 00) so a plain truecolor TGA is not detected
 * as a cursor (the baseline regression). A valid TGA never starts like the ICO
 * signature because indexed TGA requires a colormap type byte of 1. */
static const uint8_t qw_magic_tga_type2[] = {0x00u, 0x00u, 0x02u, 0x00u,
                                             0x00u, 0x00u, 0x00u};
static const uint8_t qw_magic_tga_type10[] = {0x00u, 0x00u, 0x0Au, 0x00u,
                                              0x00u, 0x00u, 0x00u};
static const uint8_t qw_magic_tga_type3[] = {0x00u, 0x00u, 0x03u, 0x00u,
                                             0x00u, 0x00u, 0x00u};
static const uint8_t qw_magic_tga_type9[] = {0x00u, 0x00u, 0x09u, 0x00u,
                                             0x00u, 0x00u, 0x00u};
/* XWD header: header_size 100 (big-endian) followed by version 7 or 8. */
static const uint8_t qw_magic_xwd_v7[] = {0x00u, 0x00u, 0x00u, 0x64u,
                                          0x00u, 0x00u, 0x00u, 0x07u};
static const uint8_t qw_magic_xwd_v8[] = {0x00u, 0x00u, 0x00u, 0x64u,
                                          0x00u, 0x00u, 0x00u, 0x08u};
static const uint8_t qw_magic_mat[] = {'M', 'A', 'T', 'L', 'A', 'B', ' ',
                                       '5', '.', '0', ' ', 'M', 'A', 'T',
                                       '-', 'f', 'i', 'l', 'e'};
static const uint8_t qw_magic_imtxt[] = {
    '#', ' ', 'I', 'm', 'a', 'g', 'e', 'M', 'a', 'g', 'i', 'c', 'k', ' ',
    'p', 'i', 'x', 'e', 'l', ' ', 'e', 'n', 'u', 'm', 'e', 'r', 'a', 't',
    'i', 'o', 'n', ':'};

const QwMagic qw_image_registry_magic[] = {
    {qw_magic_png, sizeof(qw_magic_png), 0, "png", 100},
    {qw_magic_jpg, sizeof(qw_magic_jpg), 0, "jpg", 100},
    {qw_magic_gif, sizeof(qw_magic_gif), 0, "gif", 90},
    {qw_magic_bmp, sizeof(qw_magic_bmp), 0, "bmp", 90},
    {qw_magic_tiff_le, sizeof(qw_magic_tiff_le), 0, "tiff", 95},
    {qw_magic_tiff_be, sizeof(qw_magic_tiff_be), 0, "tiff", 95},
    {qw_magic_bigtiff_le, sizeof(qw_magic_bigtiff_le), 0, "tiff", 95},
    {qw_magic_bigtiff_be, sizeof(qw_magic_bigtiff_be), 0, "tiff", 95},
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
    {qw_magic_pdb, sizeof(qw_magic_pdb), 60, "pdb", 97},
    {qw_magic_ipl, sizeof(qw_magic_ipl), 0, "ipl", 99},
    {qw_magic_pgx, sizeof(qw_magic_pgx), 0, "pgx", 99},
    {qw_magic_vips, sizeof(qw_magic_vips), 0, "vips", 100},
    /* Provider descriptors require 1..100; these two rules saturate at 100. */
    {qw_magic_sf3, sizeof(qw_magic_sf3), 0, "sf3", 100},
    {qw_magic_fl32, sizeof(qw_magic_fl32), 0, "fl32", 100},
    {qw_magic_ftyp_avif, sizeof(qw_magic_ftyp_avif), 4, "avif", 97},
    {qw_magic_ftyp_avis, sizeof(qw_magic_ftyp_avis), 4, "avif", 97},
    {qw_magic_ftyp_heic, sizeof(qw_magic_ftyp_heic), 4, "heic", 97},
    {qw_magic_ftyp_heix, sizeof(qw_magic_ftyp_heix), 4, "heic", 97},
    {qw_magic_ftyp_hevc, sizeof(qw_magic_ftyp_hevc), 4, "heic", 97},
    {qw_magic_ftyp_hevx, sizeof(qw_magic_ftyp_hevx), 4, "heic", 97},
    {qw_magic_jxl, sizeof(qw_magic_jxl), 0, "jxl", 98},
    {qw_magic_jxl_container, sizeof(qw_magic_jxl_container), 0, "jxl", 99},
    {qw_magic_tga_type2, sizeof(qw_magic_tga_type2), 0, "tga", 90},
    {qw_magic_tga_type10, sizeof(qw_magic_tga_type10), 0, "tga", 90},
    {qw_magic_tga_type3, sizeof(qw_magic_tga_type3), 0, "tga", 90},
    {qw_magic_tga_type9, sizeof(qw_magic_tga_type9), 0, "tga", 90},
    {qw_magic_xwd_v7, sizeof(qw_magic_xwd_v7), 0, "xwd", 88},
    {qw_magic_xwd_v8, sizeof(qw_magic_xwd_v8), 0, "xwd", 88},
    {qw_magic_mat, sizeof(qw_magic_mat), 0, "mat", 85},
    {qw_magic_imtxt, sizeof(qw_magic_imtxt), 0, "imtxt", 85}};
_Static_assert(sizeof(qw_image_registry_magic) /
                       sizeof(qw_image_registry_magic[0]) ==
                   QWIMAGE_REGISTRY_MAGIC_COUNT,
               "magic table count mismatch");

/* -------------------------------------------------------- read codecs --- */

static int qwimage_pnm_or_pam_probe(const void *data, size_t size)
{
    return qwimage_pnm_probe(data, size) || qwimage_pam_probe(data, size);
}

static int qwimage_apng_decode_default(const void *data, size_t size,
                                       QwPageImage *out_page)
{
    return qwimage_apng_decode_frame(data, size, 0u, out_page);
}

static int qwimage_ico_decode_best_entry(const void *data, size_t size,
                                         QwPageImage *out_page)
{
    return qwimage_icon_decode_best(data, size, QW_ICON_CONTAINER_ICO,
                                    out_page);
}

static int qwimage_cur_decode_best_entry(const void *data, size_t size,
                                         QwPageImage *out_page)
{
    return qwimage_icon_decode_best(data, size, QW_ICON_CONTAINER_CUR,
                                    out_page);
}

static int qwimage_dcx_decode_default(const void *data, size_t size,
                                      QwPageImage *out_page)
{
    return qwimage_dcx_decode_page(data, size, 0u, out_page);
}

static int qwimage_tiff_decode_default(const void *data, size_t size,
                                       QwPageImage *out_page)
{
    return qwimage_tiff_decode_page((const uint8_t *)data, size, 0u,
                                    out_page);
}

/* Recognition priority is significant and matches the pre-layering dispatcher:
 * every probe that used to run before the JPEG fallback keeps its position.
 * The JPEG entry is last; image_decode.c validates JPEG dimensions before the
 * ordered probes so malformed JPEG input still reports a format error. */
static const QwImageReadCodec qw_image_read_codecs[] = {
    {"png", qwimage_png_probe, qwimage_png_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"bmp", qwimage_bmp_probe, qwimage_bmp_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"gif", qwimage_gif_probe, qwimage_gif_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"jp2", qwimage_jp2_probe, qwimage_jp2_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"psd", qwimage_psd_probe, qwimage_psd_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"hdr", qwimage_hdr_probe, qwimage_hdr_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"avif", qwimage_avif_probe, qwimage_avif_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"heic", qwimage_heic_probe, qwimage_heic_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"jxl", qwimage_jxl_probe, qwimage_jxl_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"pnm", qwimage_pnm_or_pam_probe, qwimage_pnm_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"qoi", qwimage_qoi_probe, qwimage_qoi_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"wbmp", qwimage_wbmp_probe, qwimage_wbmp_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"pcx", qwimage_pcx_probe, qwimage_pcx_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"pfm", qwimage_pfm_probe, qwimage_pfm_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"dds", qwimage_dds_probe, qwimage_dds_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"xpm", qwimage_xpm_probe, qwimage_xpm_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"sgi", qwimage_sgi_probe, qwimage_sgi_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"ras", qwimage_ras_probe, qwimage_ras_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"dcm", qwimage_dcm_probe, qwimage_dcm_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"psb", qwimage_psb_probe, qwimage_psb_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"miff", qwimage_miff_probe, qwimage_miff_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"mng", qwimage_mng_probe, qwimage_mng_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"jng", qwimage_jng_probe, qwimage_jng_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"sf3", qwimage_sf3_probe, qwimage_sf3_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"vips", qwimage_vips_probe, qwimage_vips_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"pdb", qwimage_pdb_probe, qwimage_pdb_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"cin", qwimage_cineon_probe, qwimage_cineon_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"ipl", qwimage_ipl_probe, qwimage_ipl_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"pgx", qwimage_pgx_probe, qwimage_pgx_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"xv", qwimage_xv_probe, qwimage_xv_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"wpg", qwimage_wpg_probe, qwimage_wpg_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"aai", qwimage_aai_probe, qwimage_aai_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"fl32", qwimage_fl32_probe, qwimage_fl32_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"pict", qwimage_pict_probe, qwimage_pict_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"apng", qwimage_apng_probe, qwimage_apng_decode_default,
     QWIMAGE_CODEC_REGISTERED},
    {"dcx", qwimage_dcx_probe, qwimage_dcx_decode_default,
     QWIMAGE_CODEC_REGISTERED},
    {"ff", qwimage_farbfeld_probe, qwimage_farbfeld_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"fits", qwimage_fits_probe, qwimage_fits_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"cal", qwimage_cals_probe, qwimage_cals_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"vicar", qwimage_vicar_probe, qwimage_vicar_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"dpx", qwimage_dpx_probe, qwimage_dpx_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"avs", qwimage_avs_probe, qwimage_avs_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"mtv", qwimage_mtv_probe, qwimage_mtv_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"dib", qwimage_dib_probe, qwimage_dib_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"palm", qwimage_palm_probe, qwimage_palm_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"xwd", qwimage_xwd_probe, qwimage_xwd_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"sixel", qwimage_sixel_probe, qwimage_sixel_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"imtxt", qwimage_txt_probe, qwimage_txt_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"exr", qwimage_exr_probe, qwimage_exr_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"viff", qwimage_viff_probe, qwimage_viff_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"otb", qwimage_otb_probe, qwimage_otb_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"mat", qwimage_mat_probe, qwimage_mat_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    /* RAW is recognised for diagnostics only; its decoder is a placeholder
     * that always reports UNSUPPORTED and it is not a readable format. */
    {"raw", qwimage_raw_probe, qwimage_raw_decode_page,
     QWIMAGE_CODEC_PROBE_ONLY},
    /* XCF and PIC decoders exist in-tree but are unregistered and untested;
     * they stay reachable through decode for backwards compatibility, are not
     * advertised as supported, and are pending a wiring/removal decision. */
    {"xcf", qwimage_xcf_probe, qwimage_xcf_decode_page,
     QWIMAGE_CODEC_EXPERIMENTAL},
    {"xbm", qwimage_xbm_probe, qwimage_xbm_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"ico", qwimage_ico_probe, qwimage_ico_decode_best_entry,
     QWIMAGE_CODEC_REGISTERED},
    {"cur", qwimage_cur_probe, qwimage_cur_decode_best_entry,
     QWIMAGE_CODEC_REGISTERED},
    {"tiff", qwimage_tiff_probe, qwimage_tiff_decode_default,
     QWIMAGE_CODEC_REGISTERED},
    {"tga", qwimage_tga_probe, qwimage_tga_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"pic", qwimage_pic_probe, qwimage_pic_decode_page,
     QWIMAGE_CODEC_EXPERIMENTAL},
    {"art", qwimage_art_probe, qwimage_art_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"webp", qwimage_webp_probe, qwimage_webp_decode_page,
     QWIMAGE_CODEC_REGISTERED},
    {"jpg", qwimage_jpeg_probe, qwimage_jpeg_decode_page,
     QWIMAGE_CODEC_REGISTERED}};

/* ------------------------------------------------------------ accessors -- */

const QwImageReadCodec *qwimage_read_codecs(size_t *out_count)
{
    if (out_count != NULL) {
        *out_count = sizeof(qw_image_read_codecs) /
                     sizeof(qw_image_read_codecs[0]);
    }
    return qw_image_read_codecs;
}

const char *const *qwimage_registry_formats(size_t *out_count)
{
    if (out_count != NULL) {
        *out_count = sizeof(qw_image_registry_formats) /
                     sizeof(qw_image_registry_formats[0]);
    }
    return qw_image_registry_formats;
}

const QwExtension *qwimage_registry_extensions(size_t *out_count)
{
    if (out_count != NULL) {
        *out_count = sizeof(qw_image_registry_extensions) /
                     sizeof(qw_image_registry_extensions[0]);
    }
    return qw_image_registry_extensions;
}

const QwMagic *qwimage_registry_magic(size_t *out_count)
{
    if (out_count != NULL) {
        *out_count = sizeof(qw_image_registry_magic) /
                     sizeof(qw_image_registry_magic[0]);
    }
    return qw_image_registry_magic;
}

const char *const *qwimage_registry_targets(size_t *out_count)
{
    if (out_count != NULL) {
        *out_count = sizeof(qw_image_registry_targets) /
                     sizeof(qw_image_registry_targets[0]);
    }
    return qw_image_registry_targets;
}

size_t qwimage_registry_format_count(void)
{
    return sizeof(qw_image_registry_formats) /
           sizeof(qw_image_registry_formats[0]);
}

const char *qwimage_registry_mime(const char *format)
{
    size_t i;
    if (format == NULL) {
        return "application/octet-stream";
    }
    for (i = 0u; i < sizeof(qw_image_mime_table) /
                       sizeof(qw_image_mime_table[0]);
         ++i) {
        if (strcmp(qw_image_mime_table[i].id, format) == 0) {
            return qw_image_mime_table[i].mime;
        }
    }
    return "application/octet-stream";
}

int qwimage_registry_format_is_readable(const char *format)
{
    size_t i;
    if (format == NULL) {
        return 0;
    }
    for (i = 0u; i < sizeof(qw_image_registry_formats) /
                       sizeof(qw_image_registry_formats[0]);
         ++i) {
        if (strcmp(qw_image_registry_formats[i], format) == 0) {
            return 1;
        }
    }
    return 0;
}

int qwimage_registry_target_is_supported(const char *target)
{
    size_t i;
    if (target == NULL) {
        return 0;
    }
    for (i = 0u; i < sizeof(qw_image_registry_targets) /
                       sizeof(qw_image_registry_targets[0]);
         ++i) {
        if (strcmp(qw_image_registry_targets[i], target) == 0) {
            return 1;
        }
    }
    return 0;
}

int qwimage_registry_encode_format(const char *target)
{
    size_t i;
    if (target == NULL) {
        return 0;
    }
    for (i = 0u; i < sizeof(qw_image_target_formats) /
                       sizeof(qw_image_target_formats[0]);
         ++i) {
        if (strcmp(qw_image_target_formats[i].target, target) == 0) {
            return qw_image_target_formats[i].format;
        }
    }
    return 0;
}

static int qwimage_extension_equal(const char *left, const char *right)
{
    while (*left != '\0' && *right != '\0') {
        if (qwimage_ascii_lower((unsigned char)*left) !=
            qwimage_ascii_lower((unsigned char)*right)) {
            return 0;
        }
        ++left;
        ++right;
    }
    return *left == '\0' && *right == '\0';
}

int qwimage_registry_extension_is_supported(const char *name)
{
    const char *base;
    const char *cursor;
    const char *extension;
    size_t i;

    if (name == NULL) {
        return 0;
    }
    base = name;
    for (cursor = name; *cursor != '\0'; ++cursor) {
        if (*cursor == '/' || *cursor == '\\') {
            base = cursor + 1;
        }
    }
    extension = strrchr(base, '.');
    if (extension == NULL || extension[1] == '\0') {
        return 0;
    }
    for (i = 0u; i < sizeof(qw_image_registry_extensions) /
                       sizeof(qw_image_registry_extensions[0]);
         ++i) {
        if (qw_image_registry_extensions[i].extension != NULL &&
            qwimage_extension_equal(extension,
                                    qw_image_registry_extensions[i].extension)) {
            return 1;
        }
    }
    return 0;
}

int qwimage_pixels_name_is_supported(const char *name)
{
    return qwimage_registry_extension_is_supported(name);
}
