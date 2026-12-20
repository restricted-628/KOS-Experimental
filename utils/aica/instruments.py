"""Bounded SMF 0/1/2 and PCM DLS import into the native ASQ/ABK builders."""
import heapq
import io
from pathlib import Path
import struct
import sys
import tempfile
import wave

TOOLS = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(TOOLS / "aica-bank-tool"), str(TOOLS / "aica-sequence-tool")]
import aica_bank
import asq


def require(test, message):
    if not test:
        raise ValueError(message)


def track_events(data, base=0, offsets=None):
    """Yield absolute ticks. Running status is local to each MTrk."""
    stream = io.BytesIO(data)

    def read(n):
        result = stream.read(n)
        require(len(result) == n, "truncated MIDI event")
        return result

    def vlq():
        value = 0
        for _ in range(4):
            b = read(1)[0]
            value = value * 128 + (b & 127)
            if b < 128:
                return value
        raise ValueError("invalid MIDI variable length")

    status = ticks = 0
    while True:
        position = base + stream.tell() if offsets else 0
        ticks += vlq()
        if offsets and position in offsets:
            yield ticks, dict(kind="marker", offset=position, text=offsets.pop(position))
        b = read(1)[0]
        if b in (240, 247):
            status = 0
            payload = read(vlq())
            yield ticks, dict(kind="sysex", status=b, payload=payload)
        elif b == 255:
            status = 0
            kind = read(1)[0]
            payload = read(vlq())
            if kind == 0x2f:
                require(not payload and not stream.read(1), "invalid end of MIDI track")
                yield ticks, dict(kind="end")
                return
            if kind in (6, 7):
                yield ticks, dict(kind="marker", text=payload.decode("utf-8", "replace"))
            if kind != 0x51:
                continue
            require(len(payload) == 3, "bad tempo")
            yield ticks, dict(kind="tempo", us=int.from_bytes(payload, "big"))
        else:
            if b >= 128:
                require(b < 240, "system messages and SysEx are unsupported")
                status, b = b, read(1)[0]
            require(status and b < 128, "invalid MIDI channel message")
            tail = 0 if 0xc0 <= status < 0xe0 else read(1)[0]
            require(tail < 128, "invalid MIDI data")
            yield ticks, dict(kind="midi", status=status, a=b, b=tail)


def song(data, sysex=None, byte_markers=None):
    require(len(data) >= 14 and data[:4] == b"MThd", "expected MIDI header")
    length, fmt, count, division = struct.unpack_from(">IHHH", data, 4)
    require(length == 6 and ((fmt == 0 and count == 1) or (fmt in (1, 2) and 1 <= count <= 128)),
            "expected MIDI format 0, 1 or 2 with up to 128 tracks")
    smpte = division & 0x8000
    tempo = 500000
    if smpte:
        rate, ticks = 256 - (division >> 8), division & 255
        require(rate in (24, 25, 29, 30) and ticks, "invalid SMPTE division")
        # 29 encodes 30000/1001 frames per second. Keep ticks unchanged.
        division = (30 if rate == 29 else rate) * ticks
        tempo = 1001000 if rate == 29 else 1000000
    require(1 <= division <= 9600, "unsupported MIDI division")
    offsets = dict(byte_markers or {})
    tracks, offset = [], 14
    for _ in range(count):
        require(offset + 8 <= len(data) and data[offset:offset+4] == b"MTrk", "expected MIDI track")
        size = int.from_bytes(data[offset+4:offset+8], "big")
        offset += 8
        require(size <= len(data) - offset, "truncated MIDI track")
        tracks.append(track_events(memoryview(data)[offset:offset+size], offset, offsets))
        offset += size
    require(offset == len(data), "unexpected data after MIDI tracks")

    # Merge simultaneous tracks stably. Independent patterns each have
    # their own tempo, delta origin, end tick and marker timeline.
    patterns = tracks if fmt == 2 else [heapq.merge(*tracks, key=lambda item: item[0])]
    programs, markers = [], []
    total = 0
    for index, pattern in enumerate(patterns):
        events = []
        last = end = 0
        identity = {"program": index} if fmt == 2 else {}
        for tick, event in pattern:
            if event["kind"] == "sysex":
                require(sysex is not None, "SysEx requires explicit metadata export")
                require(len(sysex) < 4096 and tick <= 0xffffffff, "SysEx event budget exceeded")
                sysex.append(dict(**identity, tick=tick, status=event["status"], payload=event["payload"].hex()))
            elif smpte and event["kind"] == "tempo":
                continue
            elif event["kind"] == "end":
                end = tick
            elif event["kind"] == "marker":
                require(len(markers) < 4096, "too many cues")
                marker = dict(**identity, tick=tick, text=event["text"])
                if "offset" in event:
                    marker["offset"] = event["offset"]
                markers.append(marker)
            else:
                require(total + len(events) < asq.MAX_EVENTS - 1, "MIDI event budget exceeded")
                events.append(dict(event, delta=tick-last))
                last = tick
        events.append(dict(kind="end", delta=end-last))
        total += len(events)
        require(total <= asq.MAX_EVENTS, "MIDI event budget exceeded")
        programs.append(dict(tpqn=division, tempo_us=tempo, events=events))
    if offsets:
        raise ValueError(f"MIDI offset {min(offsets)} is not an event boundary")
    return asq.build({"programs": programs}), markers


def score_patches(paths, gm_drums):
    """Follow the native port's initial state, CC32 and program changes."""
    patches = set()
    for path in paths:
        score, _ = song(aica_bank.read_bounded(path, 32 * 1024 * 1024))
        for pattern in asq.inspect(score)["programs"]:
            banks, programs = [0] * 16, [0] * 16
            for event in pattern["events"]:
                if event["kind"] != "midi":
                    continue
                channel = event["status"] & 15
                op = event["status"] & 0xf0
                if op == 0xb0 and event["a"] == 32:
                    banks[channel] = event["b"]
                elif op == 0xc0:
                    programs[channel] = event["a"]
                elif op == 0x90 and event["b"]:
                    patches.add((banks[channel], programs[channel], int(gm_drums and channel == 9)))
                    require(len(patches) <= aica_bank.MAX_ZONES, "too many requested patches")
    require(patches, "scores contain no notes")
    return patches


def chunks(data):
    pos = 0
    while pos < len(data):
        require(len(data) - pos >= 8, "short RIFF header")
        tag, size = struct.unpack_from("<4sI", data, pos)
        start = pos + 8
        end = start + size
        require(end + (size & 1) <= len(data), "short RIFF chunk")
        if tag == b"LIST":
            require(size >= 4, "short LIST")
            tag, start = bytes(data[start:start+4]), start + 4
        yield tag, data[start:end], pos
        pos = end + (size & 1)


def one(data, name, optional=False):
    found = [part for tag, part, _ in chunks(data) if tag == name]
    if optional and not found:
        return None
    require(len(found) == 1, f"missing or duplicate {name!r}")
    return found[0]


def unpack(fmt, data):
    require(len(data) >= struct.calcsize(fmt), "short DLS record")
    return struct.unpack_from(fmt, data)


def envelope(mix):
    """Approximate constant EG1 times at reference pitch, with key rate zero."""
    result = {}
    # AEG rate rises about two register steps per halving of duration.
    # At reference pitch attack 7 is about 1 s, release 8 about 11.1 s.
    for dest, field, base in ((0x206, "attack", 7), (0x207, "decay1", 15),
                              (0x209, "release", 15)):
        if dest in mix:
            rate = round(base - mix[dest] / (600 * 65536))
            result[field] = max(1, min(31, rate))
    if 0x20a in mix:
        sustain = max(0, min(1, mix[0x20a] / (1000 * 65536)))
        result["decay_level"] = round(31 * (1 - sustain))
        if sustain < 1:
            result.setdefault("decay1", 31)
    return result


def static_mix(parent):
    """Return static gain and pan and preserve non-static connections."""
    block = one(parent, b"lart", True)
    if block is None:
        return None
    mix = {}
    routes = []
    for tag, data, _ in chunks(block):
        if tag != b"art1":
            continue
        start, count = unpack("<II", data)
        require(start >= 8 and start + 12 * count == len(data), "bad DLS articulation")
        for src, ctl, dst, transform, scale in struct.iter_unpack("<4Hi", data[start:]):
            if src or ctl or transform or dst not in (1, 3, 4, 0x206, 0x207, 0x209, 0x20a):
                routes.append((src, ctl, dst, transform, scale))
                continue
            mix[dst] = scale
    return mix, routes


def instruments(data, patches=None, report=None):
    """Import Level 1 PCM regions. Use native envelope defaults for articulation."""
    require(data[:4] == b"RIFF" and data[8:12] == b"DLS " and
            int.from_bytes(data[4:8], "little") + 8 == len(data), "bad DLS container")
    body = memoryview(data)[12:]
    pool = one(body, b"ptbl")
    size, count = unpack("<II", pool)
    require(8 <= size and size + 4 * count <= len(pool) and count <= 65536, "bad DLS cues")
    waves = {off: part for tag, part, off in chunks(one(body, b"wvpl")) if tag == b"wave"}
    samples, zones, links = [], [], {}
    skipped = boosts = stereo_pan = 0
    routes = []
    selected = set()
    with tempfile.TemporaryDirectory() as tmp:
        for tag, instrument, _ in chunks(one(body, b"lins")):
            if tag != b"ins ":
                continue
            regions, bank, program = unpack("<III", one(instrument, b"insh"))
            patch = (bank & 0x7fffffff, program, bank >> 31)
            if patches is not None and patch not in patches:
                continue
            require(patch[0] < 128 and program < 128 and regions, "expected populated seven-bit patch")
            selected.add(patch)
            defaults = static_mix(instrument) or ({}, [])
            region_count = 0
            for kind, region, _ in chunks(one(instrument, b"lrgn")):
                if kind != b"rgn ":
                    continue
                region_count += 1
                lo, hi, quiet, loud = unpack("<4H", one(region, b"rgnh"))
                index, = unpack("<8xI", one(region, b"wlnk"))
                require(index < count, "bad DLS wave index")
                offset, = unpack("<I", pool[size + 4*index:])
                require(offset in waves, "unknown DLS pool offset")
                wave_data = waves[offset]
                tuning = one(region, b"wsmp", True)
                if tuning is None:
                    tuning = one(wave_data, b"wsmp")
                length, key, cents, attenuation, _, loops = unpack("<IHhiII", tuning)
                require(20 <= length <= len(tuning) and loops <= 1, "bad DLS sample parameters")
                loop = {}
                if loops:
                    width, mode, start, frames = unpack("<4I", tuning[length:])
                    require(16 <= width <= len(tuning)-length and mode == 0, "expected forward loop")
                    loop = dict(loop_start=start, loop_end=start+frames)
                identity = (offset, tuple(loop.values()))
                if identity not in links:
                    fmt, channels, rate, _, align, bits = unpack("<HHIIHH", one(wave_data, b"fmt "))
                    pcm = one(wave_data, b"data")
                    width = bits // 8
                    require(fmt == 1 and channels in (1, 2) and bits in (8, 16) and
                            align == channels * width and 0 < rate <= 192000 and
                            0 < len(pcm) <= 65534*align and len(pcm) % align == 0,
                            "expected short mono or stereo PCM wave")
                    require(len(samples) + channels <= aica_bank.MAX_SAMPLES, "too many waves")
                    links[identity] = []
                    for channel in range(channels):
                        mono = bytearray(len(pcm) // channels)
                        for byte in range(width):
                            mono[byte::width] = pcm[channel*width+byte::align]
                        name = f"wave{len(samples)}"
                        with wave.open(str(Path(tmp) / name) + ".wav", "wb") as out:
                            out.setparams((1, width, rate, 0, 'NONE', 'not compressed'))
                            out.writeframes(mono)
                        samples.append(dict(name=name, wav=name+".wav", **loop))
                        links[identity].append(name)
                mix, ignored = static_mix(region) or defaults
                skipped += len(ignored)
                require(skipped <= 65536, "too many region modulation connections")
                if ignored:
                    routes.append(dict(bank=patch[0], program=program, drum=patch[2],
                                       keys=[lo, hi], velocities=[max(1, quiet), loud],
                                       connections=ignored))
                controls = envelope(mix)
                if 3 in mix:
                    offset_cents = cents + round(mix[3] / 65536)
                    shift = round(offset_cents / 100)
                    shifted = max(0, min(127, key - shift))
                    cents = offset_cents - (key - shifted) * 100
                    key = shifted
                    require(abs(cents) <= 100, "pitch outside ABK tuning range")
                # DLS Level 1 errata define attenuation as signed gain.
                # Q16 tenths of a decibel and tenths of a percent.
                gain = attenuation + mix.get(1, 0)
                boosts += gain > 0
                volume = round(255 * 10 ** (min(0, gain) / (200 * 65536)))
                balance = mix.get(4, 0) / (1000 * 65536)
                pan = max(0, min(255, round(255 * (0.5 + balance))))
                stereo_pan += bool(balance and len(links[identity]) == 2)
                for channel, name in enumerate(links[identity]):
                    require(len(zones) < aica_bank.MAX_ZONES, "too many instrument zones")
                    zone = dict(sample=name, volume=volume, pan=pan, bank=bank & 127, drum=bank >> 31,
                                program=program, key_low=lo, key_high=hi, root_key=key,
                                fine_cents=cents, velocity_low=max(1, quiet), velocity_high=loud)
                    zone.update(controls)
                    if len(links[identity]) == 2:
                        zone.update(layer=channel, pan=channel*255)
                    zones.append(zone)
            require(region_count == regions, "unsupported or missing DLS regions")
        if patches is not None and patches - selected:
            raise ValueError(f"missing DLS patches (bank, program, drum): {sorted(patches-selected)}")
        version = 2 if any("layer" in z for z in zones) else 1
        image = aica_bank.build(dict(version=version, samples=samples, zones=zones), tmp)
        if report is not None:
            report["unmapped_region_connections"] = skipped
            if routes:
                report["modulation"] = routes
            report["clamped_boost_regions"] = boosts
            report["ignored_stereo_pan_regions"] = stereo_pan
        return image, [dict(bank=b, program=p, drum=d) for b, p, d in sorted(selected)]
