# KallistiOS ##version##
#
# arch/dreamcast/hardware/pvr/Makefile
# (c)2002 Megan Potter
#

# Memory management
OBJS := pvr_mem_core.o pvr_mem.o pvr_mem_reservation.o

# Scanout mode validation and raster callbacks
OBJS += video_mode.o video_raster.o

# Internal functions
OBJS += pvr_buffers.o pvr_irq.o pvr_multipass_layout.o

# Init / Shutdown / Globals / Misc
OBJS += pvr_init_shutdown.o pvr_globals.o pvr_misc.o pvr_events.o

# Fast Tile Accelerator upload function
OBJS += pvr_send_to_ta.o

# Fog
OBJS += pvr_fog.o

# Palette
OBJS += pvr_palette.o

# Primitives / scene management
OBJS += pvr_prim.o pvr_scene.o

# Texture handling
OBJS += pvr_texture.o pvr_texture_layout.o pvr_texture_reservation.o \
	pvr_texture_heap.o pvr_texture_request.o pvr_dma.o \
	pvr_readback.o

# Second PVR
OBJS += pvr2.o

include $(KOS_BASE)/Makefile.prefab

pvr_texture.o pvr_texture_layout.o pvr_texture_request.o: pvr_texture_vq.h
pvr_buffers.o pvr_multipass_layout.o: pvr_multipass_layout.h
video_mode.o: video_mode_internal.h
video_raster.o: video_raster_internal.h

# All users of pvr_state must agree on the layout, including nested snapshots.
$(filter-out pvr_send_to_ta.o,$(OBJS)): pvr_internal.h ../../include/dc/pvr/pvr_misc.h
