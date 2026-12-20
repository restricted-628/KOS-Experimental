"""Translate numeric effect descriptions through the SDK's actual C encoders."""
import math
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

FIELDS = ("tra twt twa xsel ysel ira iwt iwa table mwt mrd ewt ewa "
          "adrl frcl shift yrl negb zero bsel nofl masa adreb nxadr").split()


def keys(obj, required, optional=()):
    if not isinstance(obj, dict) or not set(required) <= obj.keys() <= set(required) | set(optional):
        raise ValueError(f"expected {required}, optional {optional}")


def integer(x, lo=0, hi=65535):
    if type(x) is not int or not lo <= x <= hi:
        raise ValueError(f"expected integer {lo}..{hi}, got {x!r}")
    return x


def array(items, limit, minimum=1):
    if not isinstance(items, list) or not minimum <= len(items) <= limit:
        raise ValueError(f"expected {minimum}..{limit} entries")
    return items


def row(values, count):
    return "{" + ",".join(str(integer(x, -4096, 65535)) for x in array(values, count, count)) + "}"


def assemble(patch):
    effect = patch.get("effect")
    common = ["id", "effect", "returns"]
    if effect == "gain":
        keys(patch, common + ["routes"])
        routes = array(patch["routes"], 16)
        yield 'aica_dsp_gain_route_t routes[] = {' + ','.join(row(r, 3) for r in routes) + '};'
        yield f'check(aica_dsp_build_gain(&p, routes, {len(routes)}));'
    elif effect in ("reverb", "modulation", "delay"):
        extra = {"reverb": [], "modulation": ["modulator"], "delay": ["lines", "dry", "ring"]}
        keys(patch, common + ["input", "output"] + extra[effect])
        source = integer(patch["input"], 0, 49)
        output = integer(patch["output"], 0, 15)
        if effect == "reverb":
            yield f'check(aica_dsp_build_reverb(&p, {source}, {output}));'
        elif effect == "modulation":
            mod = integer(patch["modulator"], 0, 49)
            yield f'check(aica_dsp_build_modulation(&p, {source}, {mod}, {output}));'
        else:
            lines = array(patch["lines"], 4)
            ring = integer(patch["ring"], 0, 3)
            dry = integer(patch["dry"], -4096, 4095)
            yield 'aica_dsp_delay_t delay = {' + f'{source},{output},{ring},{dry},{len(lines)},' + '{'
            yield ','.join(row(line, 3) for line in lines) + '}};'
            yield 'check(aica_dsp_build_delay(&p, &delay));'
    elif effect == "program":
        keys(patch, common + ["ring", "steps"], ["addresses"])
        yield 'check(snd_dsp_program_init(&p));'
        yield f'p.ring_size = {integer(patch["ring"], 0, 3)};'
        for j, value in enumerate(array(patch.get("addresses", []), 64, 0)):
            yield f'p.addresses[{j}] = {integer(value)};'
        steps = array(patch["steps"], 128)
        for j, data in enumerate(steps):
            keys(data, [], FIELDS + ["q12"])
            fields = ','.join(f'.{k}={integer(data[k])}' for k in FIELDS if k in data) or '0'
            q12 = integer(data.get("q12", 0), -4096, 4095)
            yield f'check(aica_dsp_encode({j}, &(aica_dsp_fields_t){{{fields}}}, &p.steps[{j}]));'
            yield f'check(aica_dsp_coefficient({q12}, &p.coefficients[{j}]));'
        yield 'const aica_dsp_fields_t idle = {.zero=1, .ysel=1};'
        yield f'for(unsigned i={len(steps)}; i<128; ++i) check(aica_dsp_encode(i, &idle, &p.steps[i]));'
    else:
        raise ValueError(f"unknown effect {effect!r}")


def stereo_patch(patch, index):
    """Use two gain routes per source and generate 128 equal-power positions."""
    keys(patch, ["id", "effect", "sources"])
    sources = array(patch["sources"], 8)
    if len(sources) not in (4, 8):
        raise ValueError("expected four or eight stereo sources")
    routes, returns, tables = [], [], []
    for i, source in enumerate(sources):
        bus, gain = array(source, 2, 2)
        bus = integer(bus, 32, 47)
        gain = integer(gain, 0, 4095)
        positions = []
        for pan in range(128):
            # The signed relative API has 64 steps left and 63 right.
            half = 64 if pan <= 64 else 63
            delta = pan - 64
            left, right = (math.isqrt(gain * gain * n // (2 * half))
                           for n in (half - delta, half + delta))
            positions.extend((left * 8, 0, right * 8))
        tables.append((4*i, positions))
        for side in (0, 1):
            routes.append([bus, 2*i + side, positions[64*3 + 2*side] // 8])
            returns.append([2*i + side, 15, 255 * side])
    return dict(id=index, effect="gain", routes=routes, returns=returns), tables


def spatial_row(gain, pan, speakers):
    """Two FIRs at offsets 0, 1, 10, 11, 20 and 21 samples, in signed Q12."""
    side = abs(pan - 64) / (64 if pan < 64 else 63)
    near = [round(gain * math.sqrt((1 + side) / 2)), 0, 0, 0, 0, 0]
    far = [0] * 6
    # Crossfade between arrival times. Split each tap over two adjacent
    # samples to roll off high frequencies as the head shadows the far ear.
    level = gain * math.sqrt((1 - 0.6 * side) / 2)
    for tap in range(3):
        weight = max(0, 1 - abs(2 * side - tap))
        total = round(level * weight)
        dark = round(total * 0.4 * side)
        far[2*tap:2*tap+2] = [total - dark, dark]
    if speakers:
        # Approximate the near speaker's spill at the opposite ear with
        # one delayed, inverted copy. Headphones already isolate the ears.
        far[2] -= round(near[0] * side * 0.35)
    return near + far if pan < 64 else far + near


def spatial_patch(patch, index):
    """Pipeline next-source reads alongside the current source's FIR pair."""
    keys(patch, ["id", "effect", "sources"], ["speakers"])
    sources = array(patch["sources"], 8)
    speakers = patch.get("speakers", True)
    if len(sources) not in (4, 8) or type(speakers) is not bool:
        raise ValueError("spatial requires four or eight sources and a boolean speakers option")

    steps = [dict(zero=1, ysel=1) for _ in range(128)]
    addresses, returns, tables = [], [], []
    for i, source in enumerate(sources):
        bus, gain = array(source, 2, 2)
        bus = integer(bus, 32, 47)
        gain = integer(gain, 0, 4095)
        base = 13 + 14*i
        ring = i * (8192 // len(sources))
        addr = len(addresses)
        addresses.extend(ring + delay for delay in (0, 1, 10, 11, 20, 21))

        # Alternate MEMS banks. Read on odd steps, latch two steps later.
        # Skip the previous source's write at offset 2 in each block.
        mem = 5 * (i % 2)
        for j, offset in enumerate((0, 4, 6, 8, 10)):
            read = base - 14 + offset if i else 1 + 2*j
            steps[read].update(mrd=1, nofl=1, masa=addr+1+j)
            steps[read+2].update(iwt=1, iwa=mem+j)

        # Negate twice for exact unity. MWT and EWT take the previous ACC
        # while the next multiply starts, including across source boundaries.
        steps[base].update(xsel=1, ira=bus, q12=-4096)
        steps[base+1].update(zero=0, bsel=1, negb=1)
        steps[base+2].update(mwt=1, nofl=1, masa=addr)
        rows = [spatial_row(gain, pan, speakers) for pan in range(128)]
        tables.append((base+2, [(v * 8) & 0xffff for row in rows for v in row]))
        for ear in range(2):
            start = base + 2 + 6*ear
            for tap, src in enumerate([bus, *range(mem, mem+5)]):
                steps[start+tap].update(xsel=1, ira=src, zero=int(tap == 0),
                                        bsel=int(tap != 0), q12=rows[64][6*ear+tap])
            steps[start+6].update(ewt=1, ewa=2*i+ear)
            returns.append([2*i+ear, 15, 255*ear])

    # One step after the last right return, ACC is zero again.
    for step, out in enumerate(range(2*len(sources), 16), start=base+15):
        steps[step].update(ewt=1, ewa=out)
    return dict(id=index, effect="program", ring=0, addresses=addresses,
                steps=steps, returns=returns), tables


def emit_positions(directory, index, tables):
    preset = (directory / f"program-{index}.dsp").read_bytes()
    with (directory / "programs.h").open("a") as header:
        layouts, shared = [], {}
        for i, (first, values) in enumerate(tables):
            width = len(values) // 128
            start = 8 + 2*first
            neutral = b"".join(v.to_bytes(2, "little") for v in values[64*width:65*width])
            if preset[start:start + len(neutral)] != neutral:
                raise ValueError("spatial coefficient layout changed")
            # Reuse identical 3 KiB FIR tables without changing the older
            # stereo constructor's individual table names.
            owner = shared.setdefault(tuple(values), i) if width == 12 else i
            layouts.append((first, width, owner))
            if owner != i:
                continue
            header.write(f"static const uint16_t aica_pan_{index}_{i}[] = {{\n")
            for j in range(0, len(values), 12):
                header.write("    " + ",".join(map(str, values[j:j+12])) + ",\n")
            header.write("};\n")
        header.write(f"static const snd_dsp_spatial_module_t aica_spatial_{index}[] = {{\n")
        for first, width, i in layouts:
            header.write(f"    {{{first},{width},64,aica_pan_{index}_{i}}},\n")
        header.write("};\n")


def build(root, spec, directory):
    keys(spec, ["programs"])
    calls, names, spatial = [], {}, {}
    for patch in array(spec["programs"], 128):
        if not isinstance(patch, dict) or "id" not in patch:
            raise ValueError("every program needs an id")
        index = integer(patch["id"], 0, 127)
        if index in names:
            raise ValueError("duplicate program id")
        names[index] = patch.get("effect")
        if names[index] == "stereo":
            patch, spatial[index] = stereo_patch(patch, index)
        elif names[index] == "spatial":
            patch, spatial[index] = spatial_patch(patch, index)
        calls.append(f'{{ current = {index}; snd_dsp_program_t p;')
        calls.extend(assemble(patch))
        outputs = [[0, 128] for _ in range(16)]
        seen = set()
        for out in array(patch["returns"], 16, 0):
            channel, level, pan = array(out, 3, 3)
            channel = integer(channel, 0, 15)
            if channel in seen:
                raise ValueError("duplicate return")
            seen.add(channel)
            outputs[channel] = [integer(level, 0, 15), integer(pan, 0, 255)]
        calls.append('snd_dsp_output_t mix[] = {' + ','.join(row(r, 2) for r in outputs) + '};')
        calls.append('emit(&p, mix); }')


    tool = root / "utils/aica-dsp-tool"
    dc = root / "kernel/arch/dreamcast"
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        (path / "patches.inc").write_text("\n".join(calls))
        exe = path / "encode"
        subprocess.run([*shlex.split(os.getenv("HOST_CC", "cc")), "-std=c11", "-O2",
                        "-I", str(path), "-I", str(tool), "-I", str(root / "tests/snd-dsp-test/include"),
                        "-I", str(dc / "include"), str(Path(__file__).with_name("emit.c")),
                        str(tool / "dsp_build.c"), str(tool / "dsp_effects.c"),
                        str(dc / "sound/snd_dsp_program.c"), "-o", str(exe)], check=True)
        with (directory / "programs.h").open("w") as header:
            info = subprocess.run([str(exe)], cwd=directory, stdout=header, stderr=subprocess.PIPE, text=True)
        if info.returncode:
            raise ValueError("DSP validation failed " + info.stderr.strip())
        sizes = [tuple(map(int, line.split())) for line in info.stderr.splitlines()]
    for index, tables in spatial.items():
        emit_positions(directory, index, tables)
    return {"programs": [{"id": index, "effect": name, "work_bytes": size,
                          "uses_ram": bool(uses_ram)}
                         for (index, name), (size, uses_ram) in zip(names.items(), sizes)]}


def audition(root, args, dest):
    """Render the same preset bytes that snd_pack_dsp loads on the console."""
    import wave
    dc = root / "kernel/arch/dreamcast"
    tool = root / "utils/aica-dsp-tool"
    image = args.source.read_bytes()
    if len(image) != 1448 or args.left == args.right:
        raise ValueError("expected one DSP1 preset and distinct inputs")
    for bus in (args.left, args.right):
        integer(bus, 32, 49)
    with wave.open(str(args.input), "rb") as wav:
        channels = wav.getnchannels()
        if channels not in (1, 2) or wav.getsampwidth() != 2 or wav.getframerate() != 44100:
            raise ValueError("audition requires mono or stereo 44100 Hz PCM16")
        frames = integer(wav.getnframes(), 1, 44100 * 600)
        tail = integer(args.tail, 0, 44100 * 30)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            executable = path / "audition"
            subprocess.run([*shlex.split(os.getenv("HOST_CC", "cc")), "-std=c11", "-O2",
                            "-I", tool, "-I", root / "tests/snd-dsp-test/include",
                            "-I", root / "addons/include", "-I", dc / "include",
                            Path(__file__).with_name("audition.c"), root / "addons/libSND/src/snd_pack.c",
                            dc / "sound/snd_dsp_program.c", "-o", executable], check=True)
            with (path / "in").open("w+b") as src, (path / "out").open("w+b") as dst:
                src.write(image)
                for start in range(0, frames, 8192):
                    count = min(frames - start, 8192)
                    chunk = wav.readframes(count)
                    if len(chunk) != count * channels * 2:
                        raise ValueError("short PCM input")
                    if channels == 1:
                        stereo = bytearray(count * 4)
                        stereo[0::4], stereo[1::4] = chunk[::2], chunk[1::2]
                        chunk = stereo
                    src.write(chunk)
                src.write(bytes(4 * tail))
                src.seek(0)
                process = subprocess.run([executable, str(args.left), str(args.right)],
                                         stdin=src, stdout=dst, stderr=subprocess.PIPE)
                if process.returncode or dst.tell() != 4 * (frames + tail):
                    raise ValueError("invalid DSP image or unsupported audition instruction")
                dst.seek(0)
                with wave.open(str(dest / "preview.wav"), "wb") as out:
                    out.setparams((2, 2, 44100, frames + tail, "NONE", ""))
                    while data := dst.read(32768):
                        out.writeframesraw(data)
    return dict(frames=frames + tail, clipped_samples=int(process.stderr), preset=image[4],
                inputs=[args.left, args.right], monitor="linear stereo returns")
