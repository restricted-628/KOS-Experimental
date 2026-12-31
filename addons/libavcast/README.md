# Optional AVCast comparison player

Build [Jilted Valkyrie's AVCast](https://github.com/JiltedValkyrie/avcast)
as a stand-alone Dreamcast ELF. KOSdec and the default SDK build have no
dependency on the player. Use KOSdec for SFD and ADX.

From the SDK root, with the Dreamcast environment active, run

```sh
git submodule update --init -- addons/libavcast/upstream addons/libavcast/audio-lab \
    addons/libkosmaths/upstream addons/libhacc/upstream addons/libsh4der/upstream \
    addons/libsh4zam/upstream
make sdk
make -C addons/libavcast player
```

The output is `.build/avcast.elf` under this directory. Set `BUILD` to
change the output directory. The comparison target enables MPEG-1 program
video, MPEG-2 elementary video, VQV1 and WAV. MP2, AAC and MP4 are disabled.
Use the upstream [player instructions](upstream/README.md) for media layout.

The SDK provides SH4ZAM and PVRX at link time. KOSMOS Maths comes from the
SDK's direct pin, including the integer transform and clamped row packer.
Only this target needs [Audio Lab](audio-lab/LICENSE) for its audio modes.
Keep the player's scene and interrupt lifecycle separate from a game's own
PVR service. Fast floating-point flags apply only to this comparison target.

See the [AVCast license](upstream/LICENSE) and
[third-party notices](upstream/THIRD_PARTY_NOTICES.md) before distribution.
