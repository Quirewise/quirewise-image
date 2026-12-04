#ifndef QWHEVC_RECON_H
#define QWHEVC_RECON_H

#include <stddef.h>
#include <stdint.h>

typedef struct QwHevcRecon QwHevcRecon;

QwHevcRecon *qwhevc_recon_create(int width, int height);
void qwhevc_recon_set_flags(QwHevcRecon *r, int strong_smoothing);
void qwhevc_recon_set_chroma_qp(QwHevcRecon *r, int cb_off, int cr_off);
void qwhevc_recon_set_db_chroma_qp(QwHevcRecon *r, int cb_off, int cr_off);
void qwhevc_recon_destroy(QwHevcRecon *r);

void qwhevc_recon_cu(QwHevcRecon *r, int x, int y, int log2_size, int part_mode,
                     const int *luma_modes, int num_pb, int chroma_mode);

void qwhevc_recon_tu(QwHevcRecon *r, int x0, int y0, int log2_size, int c_idx, int qp,
                     const int16_t *values, const uint16_t *positions, int n);
void qwhevc_recon_tu_int(QwHevcRecon *r, int x0, int y0, int log2_size, int c_idx, int qp,
                         const int16_t *values, const int *positions, int n);

/* Reconstruct the whole picture. Returns 1 on success. */
int qwhevc_recon_finish(QwHevcRecon *r);

const uint8_t *qwhevc_recon_plane(const QwHevcRecon *r, int component);
int qwhevc_recon_width(const QwHevcRecon *r, int component);
int qwhevc_recon_height(const QwHevcRecon *r, int component);

#endif
