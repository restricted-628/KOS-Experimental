/* KallistiOS: borrowed PVR textures in a Conio canvas. */
#ifndef CONIO_IMAGE_H
#define CONIO_IMAGE_H
#include <dc/pvr.h>
#include <conio/canvas.h>
__BEGIN_DECLS

struct conio_image {
    pvr_poly_hdr_t header;
    unsigned width, height;
    size_t bytes;
    uint32_t format;
    pvr_txr_surface_t surface; /* Non-owning copy for inspection. */
    unsigned palette;
};

/* Prepare once per binding. Keep the texture storage, palette and stride
   stable until the last scene using the image has completed. No upload,
   ownership transfer or change to shared PVR registers. */
int conio_image_init(conio_image_t *image, const pvr_txr_surface_t *surface,
                     unsigned palette);

/* Rebind a chain at a selected top level (minimum 8x8) and bank.
   No transfer or palette register writes. */
int conio_image_view(conio_image_t *view, const conio_image_t *source,
                     unsigned level, unsigned bank);

__END_DECLS
#endif
