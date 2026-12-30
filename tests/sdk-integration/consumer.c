/* Cross-link probes for the installed SDK. Link only. */
#include <kos.h>
#include <stdlib.h>
#include <kos/export_subset.h>
#include <vq_shared_dc.h>

#ifndef FLAGS
#define FLAGS INIT_DEFAULT
#endif
KOS_INIT_FLAGS(FLAGS);

#ifdef SUBSET
KOS_EXPORT_SUBSET(KOS_EXPORT_ITEM(malloc) KOS_EXPORT_ITEM(free),
                  KOS_EXPORT_ITEM(vmu_get_icon_shape), );
#endif

int main(void) {
#ifdef GETTERS
    uint8_t r, g, b, a, icon;
    maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_MEMCARD);
    if(dev && (vmu_get_custom_color(dev, &r, &g, &b, &a) < 0 ||
               vmu_get_icon_shape(dev, &icon) < 0))
        return 1;
    vq_shared_dc_t *group = NULL;
    return vq_shared_dc_close(&group);
#else
    return 0;
#endif
}
