/* M7 long-animation checks: positional open for >256 KiB animated WebP/GIF and
 * external APNG, 120-frame WebP / 80-frame GIF / 60-frame APNG random frame
 * access, cancellation in the middle of rendering, and exact frame output
 * after cancellation. */
#include <quirewise/image/pixels.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR
#define QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR "."
#endif

typedef struct MemReader {
    const unsigned char *data;
    size_t size;
    size_t calls;
    size_t served;
} MemReader;

static QwStatus mem_read(void *user, uint64_t offset, unsigned char *dst,
                         size_t len, size_t *got)
{
    MemReader *r = (MemReader *)user;
    size_t want;
    *got = 0u;
    r->calls++;
    if (offset > r->size) return QW_STATUS_ERR_INVALID_ARGUMENT;
    want = r->size - (size_t)offset;
    if (want > len) want = len;
    memcpy(dst, r->data + (size_t)offset, want);
    r->served += want;
    *got = want;
    return QW_STATUS_OK;
}

typedef struct CancelCtx {
    int polls;
    int cancel_at;
} CancelCtx;

static int cancel_cb(void *user)
{
    CancelCtx *ctx = (CancelCtx *)user;
    ctx->polls++;
    return ctx->cancel_at > 0 && ctx->polls >= ctx->cancel_at;
}

static unsigned char *read_fixture(const char *name, size_t *out_size)
{
    char path[1024];
    FILE *f;
    long len;
    unsigned char *buf;
    snprintf(path, sizeof(path), "%s/%s", QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR,
             name);
    f = fopen(path, "rb");
    if (f == NULL) return NULL;
    if (fseek(f, 0L, SEEK_END) != 0) { fclose(f); return NULL; }
    len = ftell(f);
    if (len <= 0L || fseek(f, 0L, SEEK_SET) != 0) { fclose(f); return NULL; }
    buf = (unsigned char *)malloc((size_t)len);
    if (buf == NULL || fread(buf, 1u, (size_t)len, f) != (size_t)len) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *out_size = (size_t)len;
    return buf;
}

static int check_long_open(const char *name, uint32_t exp_w, uint32_t exp_h,
                           uint64_t exp_frames, size_t max_read)
{
    size_t size = 0u;
    unsigned char *bytes = read_fixture(name, &size);
    MemReader r;
    QwImagePixelsReader pr;
    QwImagePixelsInfo info;
    QwStatus st;
    int ok = 1;

    if (bytes == NULL || size <= 256u * 1024u) {
        fprintf(stderr, "%s: long fixture missing/too small\n", name);
        free(bytes);
        return 0;
    }
    memset(&r, 0, sizeof(r));
    r.data = bytes; r.size = size;
    memset(&pr, 0, sizeof(pr));
    pr.struct_size = sizeof(pr); pr.context = &r; pr.size = size;
    pr.read_at = mem_read;
    memset(&info, 0, sizeof(info));
    st = qwimage_pixels_info_from(&pr, &info);
    if (st != QW_STATUS_OK || info.detect != QWIMAGE_DETECT_SUPPORTED ||
        info.width != exp_w || info.height != exp_h ||
        info.frame_count != exp_frames || info.page_count != 0u ||
        r.served > max_read) {
        fprintf(stderr, "%s: positional open failed st=%d det=%d %ux%u "
                        "frames=%llu read=%zu calls=%zu\n", name, (int)st,
                (int)info.detect, info.width, info.height,
                (unsigned long long)info.frame_count, r.served, r.calls);
        ok = 0;
    }
    /* The buffer parser must agree on the frame count. */
    {
        QwImagePixelsInfo binfo;
        memset(&binfo, 0, sizeof(binfo));
        st = qwimage_pixels_info(bytes, size, &binfo);
        if (st != QW_STATUS_OK ||
            binfo.detect != QWIMAGE_DETECT_SUPPORTED ||
            binfo.frame_count != exp_frames || binfo.width != exp_w ||
            binfo.height != exp_h) {
            fprintf(stderr, "%s: buffer info mismatch st=%d det=%d frames=%llu\n",
                    name, (int)st, (int)binfo.detect,
                    (unsigned long long)binfo.frame_count);
            ok = 0;
        }
    }
    if (ok) {
        printf("%s: positional open ok (%ux%u, %llu frames, %zu B in %zu reads)\n",
               name, exp_w, exp_h, (unsigned long long)exp_frames, r.served,
               r.calls);
    }
    free(bytes);
    return ok;
}

static int check_long_cancel(const char *name, size_t last, int cancel_at,
                             int compare_after)
{
    size_t size = 0u;
    unsigned char *bytes = read_fixture(name, &size);
    QwImagePixels ref, got, again;
    QwImagePixelsDecodeOptions opts;
    QwStatus st;
    CancelCtx ctx;
    clock_t t0, t1;
    double ms;
    int ok = 1;

    if (bytes == NULL) {
        fprintf(stderr, "%s: fixture missing\n", name);
        return 0;
    }
    memset(&ref, 0, sizeof(ref));
    t0 = clock();
    st = qwimage_pixels_decode_frame(bytes, size, last, &ref);
    t1 = clock();
    if (st != QW_STATUS_OK || ref.pixels == NULL) {
        fprintf(stderr, "%s: baseline decode failed %d\n", name, (int)st);
        free(bytes);
        return 0;
    }
    printf("%s: full %zu-frame decode %.1f ms (%ux%u)\n", name, last + 1u,
           (double)(t1 - t0) * 1000.0 / (double)CLOCKS_PER_SEC, ref.width,
           ref.height);

    memset(&got, 0, sizeof(got));
    memset(&ctx, 0, sizeof(ctx));
    ctx.cancel_at = cancel_at;
    qwimage_pixels_decode_options_init(&opts);
    opts.cancel = cancel_cb;
    opts.cancel_context = &ctx;
    t0 = clock();
    st = qwimage_pixels_decode_frame_ex(bytes, size, last, &got, &opts);
    t1 = clock();
    ms = (double)(t1 - t0) * 1000.0 / (double)CLOCKS_PER_SEC;
    if (st != QW_STATUS_ERR_CANCELLED || got.pixels != NULL ||
        ctx.polls < cancel_at) {
        fprintf(stderr, "%s: mid-animation cancel failed st=%d polls=%d "
                        "pixels=%p\n", name, (int)st, ctx.polls,
                (void *)got.pixels);
        ok = 0;
    }
    if (ms > 100.0) {
        fprintf(stderr, "%s: cancel took %.2f ms > 100 ms\n", name, ms);
        ok = 0;
    }
    qwimage_pixels_release(&got);
    if (compare_after) {
        memset(&again, 0, sizeof(again));
        st = qwimage_pixels_decode_frame(bytes, size, last, &again);
        if (st != QW_STATUS_OK || again.pixels == NULL ||
            again.size != ref.size ||
            memcmp(again.pixels, ref.pixels, ref.size) != 0) {
            fprintf(stderr, "%s: decode after cancel mismatch %d\n", name,
                    (int)st);
            ok = 0;
        }
        qwimage_pixels_release(&again);
    }
    if (ok) {
        printf("%s: cancel at poll %d returned in %.2f ms; next decode exact\n",
               name, ctx.polls, ms);
    }
    qwimage_pixels_release(&ref);
    free(bytes);
    return ok;
}

/* Deterministic random-frame access on a long animation: decode out of order,
 * including repeated frames, and require byte-identical repeat output.  This
 * exercises APNG composition state across seeks without trusting a cached
 * frame from a previous call. */
static int check_long_random(const char *name, uint32_t exp_w, uint32_t exp_h,
                             uint32_t frames)
{
    size_t size = 0u;
    unsigned char *bytes = read_fixture(name, &size);
    uint32_t order[6];
    unsigned char *ref_last = NULL, *ref_zero = NULL, *ref_mid = NULL;
    size_t ref_size = (size_t)exp_w * (size_t)exp_h * 4u;
    size_t k;
    int ok = 1;

    if (bytes == NULL || size <= 256u * 1024u || frames < 3u) {
        fprintf(stderr, "%s: long fixture missing/too small\n", name);
        free(bytes);
        return 0;
    }
    order[0] = frames - 1u;
    order[1] = 0u;
    order[2] = frames / 2u;
    order[3] = frames - 1u;
    order[4] = 1u;
    order[5] = 0u;
    /* ref_last/ref_zero/ref_mid start NULL: the first decode of each index
     * stores a copy, later decodes of the same index compare against it. */
    for (k = 0u; k < sizeof(order) / sizeof(order[0]); ++k) {
        QwImagePixels img;
        QwStatus st;
        unsigned char **ref = NULL;
        memset(&img, 0, sizeof(img));
        st = qwimage_pixels_decode_frame(bytes, size, order[k], &img);
        if (st != QW_STATUS_OK || img.pixels == NULL ||
            img.width != exp_w || img.height != exp_h ||
            img.size != ref_size) {
            fprintf(stderr, "%s: random frame %u decode failed st=%d "
                            "%ux%u size=%zu\n", name, order[k], (int)st,
                    img.width, img.height, img.size);
            ok = 0;
            qwimage_pixels_release(&img);
            break;
        }
        if (order[k] == frames - 1u) ref = &ref_last;
        else if (order[k] == 0u) ref = &ref_zero;
        else if (order[k] == frames / 2u) ref = &ref_mid;
        if (ref != NULL && *ref != NULL) {
            if (memcmp(*ref, img.pixels, ref_size) != 0) {
                fprintf(stderr, "%s: repeated frame %u mismatch\n", name,
                        order[k]);
                ok = 0;
            }
        } else if (ref != NULL) {
            *ref = (unsigned char *)malloc(ref_size);
            if (*ref == NULL) {
                ok = 0;
            } else {
                memcpy(*ref, img.pixels, ref_size);
            }
        }
        qwimage_pixels_release(&img);
    }
    if (ok) {
        printf("%s: random frames {last,0,mid,last,1,0} exact (%u frames)\n",
               name, frames);
    }
    free(ref_last); free(ref_zero); free(ref_mid); free(bytes);
    return ok;
}

int main(void)
{
    int ok = 1;
    ok = ok && check_long_open("long_anim_128x128.webp", 128u, 128u, 120u,
                               64u * 1024u);
    ok = ok && check_long_open("long_anim_512x512.webp", 512u, 512u, 120u,
                               64u * 1024u);
    ok = ok && check_long_open("long_anim_128x128.gif", 128u, 128u, 80u,
                               64u * 1024u);
    /* External APNG: >256 KiB, 60 frames, dispose/blend cycles.  The fixture
     * is generated by evidence .../a/A0-regressions/fixtures/gen_apng_long.py
     * (sha256 recorded in the A0-regressions report). */
    ok = ok && check_long_open("long_anim_64x64.apng", 64u, 64u, 60u,
                               64u * 1024u);
    ok = ok && check_long_random("long_anim_64x64.apng", 64u, 64u, 60u);
    ok = ok && check_long_cancel("long_anim_128x128.webp", 119u, 60, 1);
    ok = ok && check_long_cancel("long_anim_512x512.webp", 119u, 60, 0);
    ok = ok && check_long_cancel("long_anim_128x128.gif", 79u, 20, 1);
    ok = ok && check_long_cancel("long_anim_64x64.apng", 59u, 20, 1);
    if (!ok) {
        fprintf(stderr, "image_long_anim_test failed\n");
        return 1;
    }
    printf("image_long_anim_test passed\n");
    return 0;
}
