# Opt-in components for Dreamcast projects. Include before Makefile.rules.
# KOS_COMPONENTS holds library names without the "lib" prefix.
ifneq ($(KOS_ARCH),dreamcast)
$(error Load the Dreamcast environment before selecting components)
endif

kos_addons := $(KOS_BASE)/addons
kos_libdir := $(kos_addons)/lib/$(KOS_ARCH)
kos_media := $(kos_addons)/libkosdec
kos_codecs := SFD TM2X KVX ADX AFS ACX AHX MP2 Duck
kos_standard := PVR sh4zam MP KUI SND LZ4 conio kosh kosfat kosext2fs kosutils navi ppp pthread sh4der
kos_extra := OVL VQ $(kos_codecs)
kos_unknown := $(filter-out $(kos_standard) $(kos_extra),$(KOS_COMPONENTS))
ifneq ($(strip $(kos_unknown)),)
$(error Unknown KOS component(s) $(kos_unknown). Choose from $(kos_standard) $(kos_extra))
endif

# Resolve transitive dependencies once, independent of request order.
kos_requires_KUI := conio
kos_requires_kosh := conio
kos_requires_SFD := ADX AFS
kos_requires_TM2X := Duck AFS
kos_requires_KVX := LZ4
kos_expand = $(foreach c,$(1),$(c) $(call kos_expand,$(kos_requires_$(c))))
KOS_SELECTED := $(sort $(call kos_expand,$(KOS_COMPONENTS)))
kos_selected_codecs := $(filter $(kos_codecs),$(KOS_SELECTED))
kos_codec_dir = $(kos_media)/lib$(1)
# Most codec Makefiles use the same build and archive layout.
kos_build_KVX := .build/native
kos_codec_build = $(or $(kos_build_$(1)),.build)
kos_output_AHX := fipr/sh4
kos_codec_output = $(call kos_codec_dir,$(1))/$(call kos_codec_build,$(1))/$(if $(filter-out KVX,$(1)),$(or $(kos_output_$(1)),sh4)/)lib$(1).a
kos_archive_VQ := $(kos_addons)/libVQ/libVQ-dc.a
kos_archive = $(if $(filter $(kos_codecs),$(1)),$(call kos_codec_output,$(1)),    $(or $(kos_archive_$(1)),$(kos_libdir)/lib$(1).a))

KOS_COMPONENT_INCLUDES := $(foreach c,$(kos_selected_codecs),-I$(call kos_codec_dir,$(c))/include)
ifneq ($(filter VQ,$(KOS_SELECTED)),)
KOS_COMPONENT_INCLUDES += -I$(kos_addons)/libVQ
endif
KOS_COMPONENT_ARCHIVES := $(foreach c,$(filter-out PVR sh4zam,$(KOS_SELECTED)),$(call kos_archive,$(c)))
KOS_CORE_ARCHIVES := $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a $(kos_libdir)/libPVR.a $(kos_libdir)/libsh4zam.a
ifneq ($(strip $(KOS_COMPONENT_ARCHIVES)),)
KOS_COMPONENT_LIBS := -Wl,--start-group $(KOS_COMPONENT_ARCHIVES) -Wl,--end-group
endif

# Let each owner refresh its own archive. Never install into a shared sysroot.
.PHONY: kos-refresh-components kos-validate
kos-validate:
	@echo "Selected components: $(KOS_SELECTED)"

# Use explicit output directories so a parent project's BUILD never leaks
# into a codec build or its clean rule.
kos_build_args_OVL := $(kos_addons)/libOVL all
kos_build_args_VQ := $(kos_addons)/libVQ dreamcast
kos_build_args = $(or $(kos_build_args_$(1)),$(call kos_codec_dir,$(1)) sh4 BUILD=$(call kos_codec_build,$(1)))
define kos_optional_rule
$(call kos_archive,$(1)): kos-refresh-components
	$$(MAKE) -C $(call kos_build_args,$(1))
	@test -s $$@ || { echo "Missing default archive $$@. Check component build overrides."; exit 1; }
endef
$(foreach c,$(filter $(kos_extra),$(KOS_SELECTED)),$(eval $(call kos_optional_rule,$(c))))

.PHONY: kos-components
kos-components: $(KOS_CORE_ARCHIVES) $(KOS_COMPONENT_ARCHIVES)

kos_clean_codecs := $(addprefix kos-clean-,$(kos_selected_codecs))
.PHONY: kos-clean-components $(kos_clean_codecs)
$(kos_clean_codecs): kos-clean-%:
	$(MAKE) -C $(call kos_codec_dir,$*) clean BUILD=$(call kos_codec_build,$*)

kos-clean-components: $(kos_clean_codecs)
ifneq ($(filter OVL,$(KOS_SELECTED)),)
	$(MAKE) -C $(kos_addons)/libOVL clean
endif
ifneq ($(filter VQ,$(KOS_SELECTED)),)
	$(MAKE) -C $(kos_addons)/libVQ clean
endif
