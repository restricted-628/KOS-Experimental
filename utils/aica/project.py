"""Assemble native mixed sound packs with stable, user-assigned cue IDs."""
from contextlib import ExitStack
import hashlib
import io
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile
import struct
import wave

from instruments import aica_bank, asq, instruments, require, score_patches, song
from programs import array, integer, keys

def expand_ulaw(code):
    value = code ^ 255
    magnitude = ((132 + 8 * (value & 15)) << ((value >> 4) & 7)) - 132
    return struct.pack("<h", -magnitude if value & 128 else magnitude)


ULAW = tuple(expand_ulaw(i) for i in range(256))

TYPES = {"data": 1, "wave": 2, "abk": 3, "dls": 3, "asq": 4, "midi": 4,
         "stems": 5, "dsp": 6, "capture": 2}


def check_pack(path):
    root = Path(__file__).resolve().parents[2]
    dc = root / "kernel/arch/dreamcast"
    with tempfile.TemporaryDirectory() as tmp, path.open("rb") as pack:
        checker = Path(tmp) / "check-pack"
        subprocess.run([*shlex.split(os.getenv("HOST_CC", "cc")), "-std=c11", "-O2",
                        "-I", root / "utils/host/chunk/include",
                        "-I", root / "addons/include", "-I", dc / "include",
                        Path(__file__).with_name("check-pack.c"),
                        root / "addons/libSND/src/snd_pack.c",
                        dc / "sound/snd_dsp_program.c", "-o", checker], check=True)
        require(subprocess.run([checker], stdin=pack).returncode == 0,
                "sound pack failed SDK validation")


def stems(files, out):
    with ExitStack() as stack:
        inputs = [stack.enter_context(wave.open(str(path), "rb")) for path in files]
        rate = inputs[0].getframerate()
        channels = inputs[0].getnchannels()
        length = max(w.getnframes() for w in inputs)
        stride = channels * 2
        require(8000 <= rate <= 48000 and channels in (1, 2) and 0 < length and
                length * stride * len(files) < (1 << 32)-32, "unsupported stem dimensions")
        for w in inputs:
            require(w.getframerate() == rate and w.getsampwidth() == 2 and
                    w.getnchannels() == channels and w.getnframes() > 0, "use matching PCM16 tracks")
        out.write(struct.pack("<8s4I8x", b"KOSSTEM\0", rate, channels, len(inputs), length))
        for start in range(0, length, 4096):
            frames = min(length-start, 4096)
            block = bytearray(frames * stride * len(inputs))
            for channel, w in enumerate(inputs):
                data = w.readframes(frames)
                require(len(data) == min(frames, max(0, w.getnframes()-start))*stride,
                        "truncated stem")
                for j in range(stride):
                    block[channel*stride+j:len(data)*len(inputs):stride*len(inputs)] = data[j::stride]
            out.write(block)


def cue_markers(asset):
    if "markers" not in asset:
        return []
    require(asset["type"] in ("wave", "capture", "midi"), "markers require PCM or MIDI")
    unit = "offset" if asset["type"] == "midi" else "frame"
    markers = array(asset["markers"], 4096)
    for marker in markers:
        keys(marker, [unit, "text"])
        integer(marker[unit], 0, 0xffffffff)
        require(isinstance(marker["text"], str), "expected marker text")
    return sorted(markers, key=lambda m: m[unit])


def build(spec, base, dest):
    keys(spec, ["assets"], ["budget"])
    budget = spec.get("budget", {})
    keys(budget, [], ["extra_bytes", "limit_bytes"])
    pool = 2*1024*1024 - 0x30000
    limit = integer(budget.get("limit_bytes", pool), 0, pool)
    extra = integer(budget.get("extra_bytes", 0), 0, pool)
    resident = largest_ring = 0
    assets = array(spec["assets"], 1024)
    names, items, directory = set(), [], bytearray()
    with (dest / "sounds.ksp").open("w+b") as out, (dest / "cues.h").open("w") as header:
        header.write("#pragma once\n")
        out.seek(32 * (1 + len(assets)))
        for asset in assets:
            keys(asset, ["name", "id", "type"],
                 ["source", "tracks", "volume", "pan", "group", "variation", "scores", "gm_drums",
                  "export_sysex", "rate", "encoding", "markers"])
            if "rate" in asset or "encoding" in asset:
                require(asset["type"] == "capture", "rate and encoding require a capture")
            if "export_sysex" in asset:
                require(asset["type"] == "midi" and type(asset["export_sysex"]) is bool,
                        "export_sysex requires MIDI and a boolean")
            if "scores" in asset or "gm_drums" in asset:
                require(asset["type"] == "dls" and "scores" in asset, "scores require a DLS asset")
            name, kind = asset["name"], asset["type"]
            require(isinstance(name, str) and re.fullmatch("[A-Z][A-Z0-9_]{0,62}", name)
                    and name not in names, "invalid or duplicate cue name")
            names.add(name)
            require(isinstance(kind, str) and kind in TYPES, "unsupported asset type")
            cue = integer(asset["id"], 1, 0xffffffff)
            require(not items or items[-1]["id"] < cue, "cue ids must increase")
            header.write(f"#define SND_CUE_{name} {cue}u\n")
            start = out.tell()
            info = dict(id=cue, name=name, type=kind, offset=start)
            markers = cue_markers(asset)
            if kind == "stems":
                require("source" not in asset and "tracks" in asset, "expected tracks")
                files = array(asset["tracks"], 16)
                require(all(isinstance(v, str) for v in files), "expected WAV paths")
                stems([base / name for name in files], out)
            else:
                require(isinstance(asset.get("source"), str) and "tracks" not in asset, "expected source")
                data = aica_bank.read_bounded(base / asset["source"], 32*1024*1024)
                if kind == "midi":
                    records = [] if asset.get("export_sysex") else None
                    offsets = {m["offset"]: m["text"] for m in markers}
                    require(len(offsets) == len(markers), "duplicate MIDI offset")
                    data, info["markers"] = song(data, records, offsets)
                    if records is not None:
                        info["sysex"] = records
                elif kind == "dls":
                    patches = None
                    if "scores" in asset:
                        scores = array(asset["scores"], 128)
                        require(all(isinstance(v, str) for v in scores), "expected MIDI paths")
                        gm = asset.get("gm_drums", False)
                        require(type(gm) is bool, "gm_drums must be boolean")
                        patches = score_patches((base / name for name in scores), gm)
                        info["gm_drums"] = gm
                    data, info["patches"] = instruments(data, patches, info)
                    info["payload_bytes"] = aica_bank.validate(data)["payload_bytes"]
                    info["conversion"] = "PCM regions with nominal EG1 rates, sample gain, static pitch, gain and mono pan."
                elif kind == "abk":
                    aica_bank.validate(data)
                elif kind == "capture":
                    rate = integer(asset.get("rate"), 1, 192000)
                    encoding = asset.get("encoding", "pcm16le")
                    require(encoding in ("pcm16le", "ulaw"), "unsupported capture encoding")
                    if encoding == "ulaw":
                        # Translate both byte planes without a per-sample pointer list.
                        pcm = bytearray(2 * len(data))
                        pcm[0::2] = data.translate(bytes(pair[0] for pair in ULAW))
                        pcm[1::2] = data.translate(bytes(pair[1] for pair in ULAW))
                        data = pcm
                    require(data and not len(data) % 2, "expected complete mono samples")
                    buf = io.BytesIO()
                    with wave.open(buf, "wb") as wav:
                        wav.setparams((1, 2, rate, 0, "NONE", ""))
                        wav.writeframes(data)
                    data = buf.getvalue()
                elif kind == "dsp":
                    require(len(data) == 1448 and data[:4] == b"DSPP" and data[5] <= 3,
                            "expected native DSP preset")
                    info["ring_allocation"] = (16384 << data[5]) + 2048
                    largest_ring = max(largest_ring, info["ring_allocation"])
                elif kind == "wave":
                    require(data[:4] == b"RIFF" and data[8:12] == b"WAVE", "expected WAV")
                if markers and TYPES[kind] == 2:
                    with wave.open(io.BytesIO(data), "rb") as wav:
                        require(wav.getnchannels() in (1, 2) and wav.getsampwidth() in (1, 2)
                                and 1 <= wav.getframerate() <= 192000, "expected PCM8 or PCM16")
                        require(markers[-1]["frame"] < wav.getnframes(), "marker past last PCM frame")
                        wav.setpos(wav.getnframes() - 1)
                        require(len(wav.readframes(1)) == wav.getnchannels()*wav.getsampwidth(),
                                "truncated PCM data")
                    info["markers"] = markers
                if TYPES[kind] in (3, 4):
                    allocation = (len(data) + 31) & ~31
                    if TYPES[kind] == 4:
                        entries = sum(len(p["events"]) for p in asq.inspect(data)["programs"])
                        allocation += (entries*16 + 31) & ~31
                    info["resident_bytes"] = allocation
                    resident += allocation
                out.write(data)
            size = out.tell() - start
            require(size > 0, "empty asset")
            out.write(bytes(-size % 32))
            require(out.tell() < 1 << 32, "pack too large")
            metadata = [integer(asset.get(k, default), 0, 255)
                        for k, default in (("volume", 255), ("pan", 128), ("group", 0), ("variation", 0))]
            directory.extend(struct.pack("<4I4B12x", cue, TYPES[kind], start, size, *metadata))
            items.append(dict(info, bytes=size))
        length = out.tell()
        out.seek(0)
        out.write(struct.pack("<8sII16x", b"KOSPACKS", len(items), length))
        out.write(directory)
        out.seek(0)
        digest = hashlib.sha256()
        for chunk in iter(lambda: out.read(65536), b""):
            digest.update(chunk)
    check_pack(dest / "sounds.ksp")
    with (dest / "markers.h").open("w") as header:
        header.write("#pragma once\n#include <dc/sound/scene.h>\n")
        for item in items:
            groups = {}
            for index, marker in enumerate(item.get("markers", [])):
                groups.setdefault(marker.get("program"), []).append((index, marker))
            for program, entries in groups.items():
                prefix = "snd_markers_" if program is None else f"snd_markers_p{program}_"
                header.write("static const snd_marker_t " + prefix + item["name"] + "[] = {\n")
                for index, marker in entries:
                    position = marker["tick"] if "tick" in marker else marker["frame"]
                    header.write(f"    {{{position}ULL,{index}u}},\n")
                header.write("};\n")
    with (dest / "modulation.h").open("w") as header:
        header.write("#pragma once\n#include <dc/sound/scene.h>\n")
        for item in items:
            if not item.get("modulation"):
                continue
            header.write("static const snd_modulation_t snd_routes_" + item["name"] + "[] = {\n")
            for zone in item["modulation"]:
                match = [zone["bank"], zone["program"], zone["drum"], *zone["keys"], *zone["velocities"]]
                for route in zone["connections"]:
                    header.write("    {" + ",".join(map(str, [*match, *route])) + "},\n")
            header.write("};\n")
    with (dest / "midi.h").open("w") as header:
        header.write("#pragma once\n#include <dc/sound/scene.h>\n")
        for item in items:
            groups = {}
            for index, event in enumerate(item.get("sysex", [])):
                data = bytes.fromhex(event["payload"])
                if event["status"] == 0xf0:
                    data = b"\xf0" + data
                if not data:
                    continue
                name = f"snd_bytes_{item['name']}_{index}"
                header.write(f"static const uint8_t {name}[] = {{\n")
                for start in range(0, len(data), 32):
                    header.write(",".join(map(str, data[start:start+32])) + ",\n")
                header.write("};\n")
                groups.setdefault(event.get("program"), []).append((event["tick"], name))
            for program, blocks in groups.items():
                prefix = "snd_midi_" if program is None else f"snd_midi_p{program}_"
                header.write("static const snd_midi_block_t " + prefix + item["name"] + "[] = {\n")
                for tick, name in blocks:
                    header.write(f"    {{{tick}u, sizeof({name}), {name}}},\n")
                header.write("};\n")
    # The loader retains the old ring until the replacement is installed.
    steady = resident + largest_ring + ((extra + 31) & ~31)
    peak = steady + largest_ring
    if "budget" in spec:
        require(peak <= limit, f"sound RAM plan needs {peak} bytes, limit is {limit}")
    memory = dict(pool_bytes=pool, resident_bytes=resident, largest_ring=largest_ring,
                  extra_bytes=extra, steady_bytes=steady, peak_bytes=peak,
                  limit_bytes=limit, remaining_bytes=limit-peak)
    return dict(bytes=length, sha256=digest.hexdigest(), assets=items, memory=memory)


def preview(path, cue, dest, limit):
    """Render source PCM only. Read long stem tracks in bounded blocks."""
    integer(limit, 1, 4800000)
    with path.open("rb") as src:
        def read(size):
            data = src.read(size)
            require(len(data) == size, "short sound pack")
            return data

        magic, count, size = struct.unpack("<8sII16x", read(32))
        require(magic == b"KOSPACKS" and size == path.stat().st_size and
                1 <= count <= 1024, "bad pack header")
        start, previous, found = (1+count)*32, 0, None
        for _ in range(count):
            key, kind, pos, length = struct.unpack("<4I16x", read(32))
            require(key > previous and 1 <= kind <= 6 and pos == start and
                    length and pos+length <= size, "bad cue entry")
            if key == cue:
                found = kind, pos, length
            previous, start = key, (pos+length+31) & ~31
        require(start == size and found and found[0] in (2, 5), "expected wave or stems cue")
        kind, pos, length = found
        src.seek(pos)
        clipped = 0
        if kind == 2:
            require(length <= 32*1024*1024+44, "oversize wave")
            with wave.open(io.BytesIO(read(length)), "rb") as wav:
                rate, channels = wav.getframerate(), wav.getnchannels()
                width, total = wav.getsampwidth(), wav.getnframes()
                require(channels in (1, 2) and width in (1, 2) and
                        1 <= rate <= 192000 and total, "expected PCM8 or PCM16")
                frames = min(total, limit)
                pcm = wav.readframes(frames)
                require(len(pcm) == frames*width*channels, "short wave")
            with wave.open(str(dest / "preview.wav"), "wb") as out:
                out.setparams((channels, width, rate, 0, "NONE", ""))
                out.writeframes(pcm)
        else:
            require(length >= 32, "short stem header")
            magic, rate, channels, tracks, total = struct.unpack("<8s4I8x", read(32))
            require(magic == b"KOSSTEM\0" and 8000 <= rate <= 48000 and channels in (1, 2)
                    and 1 <= tracks <= 16 and total and
                    length == 32+total*channels*tracks*2, "bad stem dimensions")
            frames = min(total, limit)
            fmt = struct.Struct("<" + "h"*channels*tracks)
            with wave.open(str(dest / "preview.wav"), "wb") as out:
                out.setparams((2, 2, rate, 0, "NONE", ""))
                for i in range(0, frames, 4096):
                    block = bytearray()
                    for row in fmt.iter_unpack(read(min(4096, frames-i)*fmt.size)):
                        left = sum(row[::channels])
                        right = sum(row[channels-1::channels])
                        for value in (left, right):
                            sample = max(-32768, min(32767, value))
                            clipped += sample != value
                            block.extend(struct.pack("<h", sample))
                    out.writeframesraw(block)
    return dict(id=cue, rate=rate, frames=frames, total_frames=total, clipped_samples=clipped)
