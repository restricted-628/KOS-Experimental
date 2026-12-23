# Select per object. KOS supplies SH4ZAM and the KOSMOS Maths header links.
HACC_ROOT := $(KOS_BASE)/addons/libhacc/upstream
HACC_SH4DER := $(KOS_BASE)/addons/libsh4der/upstream

ifeq ($(wildcard $(HACC_ROOT)/include/hacc/hacc.h),)
$(error Initialize addons/libhacc/upstream with git submodule update --init)
endif
ifeq ($(wildcard $(HACC_SH4DER)/third_party/kosmaths/include/ksma_mesh.h),)
$(error Initialize addons/libsh4der/upstream and its third_party/kosmaths submodule)
endif

HACC_CPPFLAGS := -isystem $(KOS_BASE)/addons/libhacc/include \
                 -DSH4DER_PVRX_HAVE_RTT -include $(KOS_BASE)/addons/libhacc/include/hacc_kos.h \
                 -isystem $(HACC_ROOT)/include -isystem $(HACC_SH4DER)/include
# With INIT_MMU, sq_lock maps the TA through the TLB instead of QACR.
HACC_MMU_CPPFLAGS := $(HACC_CPPFLAGS) -DKSMA_SQSEND_NO_QACR_CHECK
