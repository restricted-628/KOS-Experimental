# HACC for KOS Experimental

[HACC](https://github.com/JiltedValkyrie/HACC) is a header-only library for
layering blend operations on the Dreamcast's main and secondary accumulation
buffers. The SDK pins `98e9aa89e1d925b3ddf8258fe9c5ea0785a87166`.
Use the fork's SH4DER, KOSMOS Maths and SH4ZAM dependencies. From the SDK root
initialize the headers before building the SDK and your game.

```sh
git submodule update --init -- addons/libhacc/upstream addons/libsh4der/upstream addons/libsh4zam/upstream
git -C addons/libsh4der/upstream submodule update --init -- third_party/kosmaths
```

Include the fragment in your game Makefile and select flags for the object
that includes `<hacc/hacc.h>`. The standard KOS rules pass `CPPFLAGS` to
the compiler. There is no HACC archive to link.

```make
include $(KOS_BASE)/addons/libhacc/hacc.mk
effects.o: CPPFLAGS += $(HACC_CPPFLAGS)
```

Use `HACC_CPPFLAGS` for the default MMU-off profile. If the game enables
the MMU with `INIT_MMU`, select `HACC_MMU_CPPFLAGS` for that object.
With the MMU on, KOS maps store queues via the TLB. The latter option omits
KOSMOS Maths' QACR-only debug assertion for that object.

## Draw a fullscreen pass

Compile a program once with `hacc_asm()` and check its return value. Use
`pvr_init_defaults()` or a configuration with direct opaque and translucent
polygon lists. Inside a fresh KOS scene, before opening any lists, call
`hacc_asm_emit_quad(program.insn, program.count, 640.0f, 480.0f)` for a
640 × 480 target. It opens and finishes both lists. Finish the scene through
KOS. Do not use this path with vertex DMA on either list.

The upstream `hacc_asm_exec_quad()` and showcase use standalone PVRX scene
hooks. The fork keeps KOS in charge of scenes, waits and resources. Skip
upstream's `make deps` when using this SDK.

Keep the upstream [MIT license](https://github.com/JiltedValkyrie/HACC/blob/98e9aa89e1d925b3ddf8258fe9c5ea0785a87166/LICENSE)
and [third-party notices](https://github.com/JiltedValkyrie/HACC/blob/98e9aa89e1d925b3ddf8258fe9c5ea0785a87166/THIRD_PARTY_NOTICES.md)
with the relevant code and assets.
