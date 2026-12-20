# libSND

Build with `gmake -C addons/libSND` in a configured Dreamcast SDK. Link `-lSND` after the application objects. The standard Dreamcast add-on build also includes it.

| Header under `dc/sound` | Use |
| --- | --- |
| `pack.h` | Mount a sound pack, stage a replacement, borrow a cue or decode a DSP preset |
| `mixer.h` | Mix PCM voices, manage priority, cross loop points and read archive slices |
| `stems.h` | Seek and mix synchronized PCM16 tracks |
| `scene.h` | Apply control curves, manage raw channel groups and dispatch markers |
| `cache.h` | Pin and reclaim sound RAM under application control |

Start with the [audio guide](../../doc/manual/audio.md#build-and-load-a-sound-pack) and [sound project](../../examples/dreamcast/sound/sound-project). Serialize operations on each object. Only `snd_loader_start` creates a worker. The application owns the stream, its output buffers, source lifetimes and shutdown. The kernel owns the AICA driver, hardware channels and transfers.
