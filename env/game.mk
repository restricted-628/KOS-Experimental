# A small C game. Existing projects can use components.mk independently.
.DEFAULT_GOAL := all
OBJS ?= main.o
PYTHON ?= python3
include $(KOS_BASE)/env/components.mk

.PHONY: all run dist clean
all: $(TARGET)
include $(KOS_BASE)/Makefile.rules

kos_project_files := $(MAKEFILE_LIST)
kos_project_inputs := $(kos_project_files) $(KOS_CORE_ARCHIVES) $(KOS_COMPONENT_ARCHIVES)
.DELETE_ON_ERROR:

ifdef KOS_OVERLAYS
# The embedded packer links a single C resident and its members.
ifeq ($(filter OVL,$(KOS_SELECTED)),)
$(error Include OVL in KOS_COMPONENTS for embedded overlays)
endif
kos_overlay_dir := $(KOS_BASE)/utils/kos-overlay
$(TARGET): main.c $(KOS_OVERLAYS) $(kos_project_inputs) $(wildcard $(kos_overlay_dir)/*.py) $(KOS_BASE)/utils/ldscripts/shlelf.xc
	$(PYTHON) -B $(kos_overlay_dir)/embedded.py --output $@ --resident main.c \
	    $(addprefix --resident-arg=,$(KOS_COMPONENT_INCLUDES) $(CPPFLAGS) $(CFLAGS)) \
	    $(addprefix --link-arg=,$(LDFLAGS) $(KOS_COMPONENT_LIBS) $(LIBS)) $(KOS_OVERLAYS)
else
override CPPFLAGS += $(KOS_COMPONENT_INCLUDES) $(KOS_CSTD) -Wall -Wextra -MD -MP
$(OBJS): $(kos_project_files)
$(TARGET): $(OBJS) $(kos_project_inputs)
	kos-cc $(LDFLAGS) -o $@ $(OBJS) $(KOS_COMPONENT_LIBS) $(LIBS)
-include $(OBJS:.o=.d)
endif

run: $(TARGET)
	$(KOS_LOADER) $(TARGET)

dist: $(TARGET)
	$(KOS_STRIP) $(TARGET)

clean:
	$(RM) $(TARGET) $(OBJS) $(OBJS:.o=.d) $(KOS_GENERATED)
