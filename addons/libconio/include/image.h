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
};

/* Prepare once per binding. Keep the texture storage, palette and stride
   stable until the last scene using the image has completed. No upload,
   ownership transfer or change to shared PVR registers. */
int conio_image_init(conio_image_t *image, const pvr_txr_surface_t *surface,
                     unsigned palette);

__END_DECLS
#endif
