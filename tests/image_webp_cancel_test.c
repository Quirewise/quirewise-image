/* M7: Image-level mid-render cancellation for animated WebP.  A jump to the
 * last frame must observe the decode cancel callback inside the package's
 * frame/composite loops (not only before/after the call), return
 * QW_STATUS_ERR_CANCELLED without publishing a buffer, and leave subsequent
 * decodes exact. */
#include <quirewise/image/pixels.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR
#define QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR "."
#endif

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

static int check_fixture(const char *name)
{
    size_t size = 0u;
    unsigned char *bytes = read_fixture(name, &size);
    QwImagePixelsInfo info;
    QwImagePixels ref, again, got;
    QwImagePixelsDecodeOptions opts;
    QwStatus st;
    size_t last;
    CancelCtx ctx;
    clock_t t0, t1;
    double elapsed_ms;
    int ok = 1;

    if (bytes == NULL) {
        fprintf(stderr, "missing fixture %s\n", name);
        return 0;
    }
    memset(&info, 0, sizeof(info));
    st = qwimage_pixels_info(bytes, size, &info);
    if (st != QW_STATUS_OK || info.frame_count < 2u) {
        fprintf(stderr, "%s: info failed / not multi-frame (%d, %llu)\n", name,
                (int)st, (unsigned long long)info.frame_count);
        free(bytes);
        return 0;
    }
    last = (size_t)info.frame_count - 1u;
    memset(&ref, 0, sizeof(ref));
    st = qwimage_pixels_decode_frame(bytes, size, last, &ref);
    if (st != QW_STATUS_OK || ref.pixels == NULL) {
        fprintf(stderr, "%s: baseline last-frame decode failed %d\n", name,
                (int)st);
        free(bytes);
        return 0;
    }

    /* Cancel after several polls: with only entry/exit polling the callback
     * would not reach this count inside a tiny fixture render. */
    memset(&got, 0, sizeof(got));
    memset(&ctx, 0, sizeof(ctx));
    ctx.cancel_at = 8;
    qwimage_pixels_decode_options_init(&opts);
    opts.cancel = cancel_cb;
    opts.cancel_context = &ctx;
    t0 = clock();
    st = qwimage_pixels_decode_frame_ex(bytes, size, last, &got, &opts);
    t1 = clock();
    elapsed_ms = (double)(t1 - t0) * 1000.0 / (double)CLOCKS_PER_SEC;
    if (st != QW_STATUS_ERR_CANCELLED || got.pixels != NULL ||
        ctx.polls < 8) {
        fprintf(stderr, "%s: mid-render cancel failed st=%d polls=%d pixels=%p\n",
                name, (int)st, ctx.polls, (void *)got.pixels);
        ok = 0;
    }
    if (elapsed_ms > 100.0) {
        fprintf(stderr, "%s: cancel took %.2f ms > 100 ms\n", name, elapsed_ms);
        ok = 0;
    }
    qwimage_pixels_release(&got);

    /* Cancel on the very first poll. */
    memset(&got, 0, sizeof(got));
    memset(&ctx, 0, sizeof(ctx));
    ctx.cancel_at = 1;
    st = qwimage_pixels_decode_frame_ex(bytes, size, last, &got, &opts);
    if (st != QW_STATUS_ERR_CANCELLED || got.pixels != NULL) {
        fprintf(stderr, "%s: first-poll cancel failed st=%d\n", name, (int)st);
        ok = 0;
    }
    qwimage_pixels_release(&got);

    /* A cancelled request must not poison the next one. */
    memset(&again, 0, sizeof(again));
    st = qwimage_pixels_decode_frame(bytes, size, last, &again);
    if (st != QW_STATUS_OK || again.pixels == NULL ||
        again.size != ref.size || again.width != ref.width ||
        again.height != ref.height ||
        memcmp(again.pixels, ref.pixels, ref.size) != 0) {
        fprintf(stderr, "%s: decode after cancel mismatch st=%d\n", name,
                (int)st);
        ok = 0;
    }
    qwimage_pixels_release(&again);
    qwimage_pixels_release(&ref);
    free(bytes);
    if (ok) {
        printf("%s: Image cancel test passed (frames=%llu, polls=%d, "
               "cancel_ms=%.2f)\n", name,
               (unsigned long long)info.frame_count, ctx.polls, elapsed_ms);
    }
    return ok;
}

int main(void)
{
    int ok = 1;
    ok = ok && check_fixture("vp8_context_animation.webp");
    ok = ok && check_fixture("anim_blend_dispose.webp");
    ok = ok && check_fixture("anim_vp8_alpha.webp");
    if (!ok) {
        fprintf(stderr, "image_webp_cancel_test failed\n");
        return 1;
    }
    printf("image_webp_cancel_test passed\n");
    return 0;
}
