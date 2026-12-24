"""Exercise the public constructors and native consumer with original fixtures."""
import json
import os
from pathlib import Path
import struct
import shlex
import subprocess
import tempfile
import sys
import wave

ROOT = Path(__file__).resolve().parents[2]
DC = ROOT / "kernel/arch/dreamcast"
TOOL = ROOT / "utils/aica/aica.py"


def riff(tag, data):
    return tag + struct.pack("<I", len(data)) + data + bytes(len(data) % 2)


def dls(channels=1, gain=0, art=b"", local=b""):
    sample = riff(b"fmt ", struct.pack("<HHIIHH", 1, channels, 22050, 44100*channels, 2*channels, 16))
    sample += riff(b"data", bytes(128) if channels == 1 else struct.pack("<hh", 11, -17)*64)
    sample += riff(b"wsmp", struct.pack("<IHhiII4I", 20, 60, -1, gain, 0, 1, 16, 0, 0, 64))
    entry = riff(b"LIST", b"wave" + sample)
    pool = riff(b"ptbl", struct.pack("<IIII", 8, 2, 0, len(entry)))
    pool += riff(b"LIST", b"wvpl" + entry * 2)

    def instrument(bank, program, wave_index):
        region = riff(b"rgnh", struct.pack("<6H", 0, 127, 0, 127, 0, 0))
        region += riff(b"wlnk", struct.pack("<8xI", wave_index))
        ins = riff(b"insh", struct.pack("<III", 1, bank, program))
        ins += riff(b"LIST", b"lrgn" + riff(b"LIST", b"rgn " + region + local))
        return riff(b"LIST", b"ins " + ins + art)

    instruments = instrument(0, 2, 0) + instrument(0x80000003, 5, 1)
    return riff(b"RIFF", b"DLS " + riff(b"colh", struct.pack("<I", 2)) +
                pool + riff(b"LIST", b"lins" + instruments))


def midi(*tracks):
    fmt = int(len(tracks) > 1)
    header = b"MThd" + struct.pack(">IHHH", 6, fmt, len(tracks), 96)
    return header + b"".join(struct.pack(">4sI", b"MTrk", len(t)) + t for t in tracks)


def run(*args, fail=False):
    proc = subprocess.run([sys.executable, TOOL, *args], text=True, capture_output=True)
    if fail:
        assert proc.returncode == 2 and not Path(args[-1]).exists(), proc.stderr
    else:
        assert not proc.returncode, proc.stderr
        return json.loads(proc.stdout)


with tempfile.TemporaryDirectory() as name:
    tmp = Path(name)
    fx = run("dsp", TOOL.with_name("example.json"), tmp / "fx")
    assert [p["uses_ram"] for p in fx["programs"]] == [False, True, True, False, False, False, True, True]
    with wave.open(str(tmp / "impulse.wav"), "wb") as wav:
        wav.setparams((2, 2, 44100, 0, "NONE", ""))
        wav.writeframes(struct.pack("<4h", 2000, -4000, 0, 0))
    for i in range(8):
        rendered = tmp / f"render{i}"
        report = run("audition", tmp / f"fx/program-{i}.dsp", tmp / "impulse.wav",
                     "--tail", "4400", rendered)
        assert report["frames"] == 4402 and report["preset"] == i
        with wave.open(str(rendered / "preview.wav")) as wav:
            pair = struct.unpack("<2h", wav.readframes(1))
            if i == 0:
                assert pair == (1000, -2000)
            if i in (6, 7):
                assert pair[0] == pair[1] < 0
            if i == 2:
                assert pair == (0, 0)
                wav.setpos(4400)
                assert struct.unpack("<2h", wav.readframes(1))[0] > 0
    unsupported = bytearray((tmp / "fx/program-0.dsp").read_bytes())
    unsupported[8 + 256 + 128 + 3] &= ~0x60  # YSEL=0 requires an unmodeled register
    (tmp / "unsupported.dsp").write_bytes(unsupported)
    run("audition", tmp / "unsupported.dsp", tmp / "impulse.wav", tmp / "bad", fail=True)
    (tmp / "bank.smsb").write_bytes(b"SMSB" + bytes(28))
    units = dict(version=2, banks=[
        dict(type="SMSB", number=1, address=0x18000, size=64, source="bank.smsb"),
        dict(type="SPSR", number=2, address=0x18100, size=256)])
    (tmp / "map").write_text(json.dumps(units))
    original = run("mlt-pack", tmp / "map", tmp / "units")
    assert original["embedded"] == 1 and original["reserved_bytes"] == 320
    assert run("mlt-unpack", tmp / "units/banks.mlt", tmp / "split") == original
    assert run("mlt-pack", tmp / "split/map.json", tmp / "again-mlt") == original
    bad = bytearray((tmp / "units/banks.mlt").read_bytes())
    for pos in (0, 8, 40, 48, 52, 96):
        bad[pos] ^= 1
        (tmp / "corrupt").write_bytes(bad)
        run("mlt-unpack", tmp / "corrupt", tmp / "bad", fail=True)
        bad[pos] ^= 1
    track = bytes.fromhex("00ff510307a120 00c002 00903c40 103c00 10ff060141 00ff2f00")
    mid = midi(track)
    (tmp / "song").write_bytes(mid)
    (tmp / "bank").write_bytes(dls())
    for path, samples in [("a", [100, 200, 300]), ("b", [50, 32760])]:
        with wave.open(str(tmp / path), "wb") as w:
            w.setparams((1, 2, 22050, 0, "NONE", ""))
            w.writeframes(struct.pack(f"<{len(samples)}h", *samples))
    assets = [dict(id=1, name="SONG", type="midi", source="song"),
              dict(id=2, name="KIT", type="dls", source="bank", scores=["song"]),
              dict(id=3, name="PING", type="wave", source="a", group=4,
                   markers=[dict(frame=2, text="tail"), dict(frame=0, text="start"),
                            dict(frame=1, text="A"), dict(frame=1, text="B")]),
              dict(id=5, name="MIX", type="stems", tracks=["a", "b"], group=3)]
    for i in range(8):
        assets.append(dict(id=10+i, name=f"FX{i}", type="dsp", source=f"fx/program-{i}.dsp"))
    spec = tmp / "pack.json"
    spec.write_text(json.dumps(dict(assets=assets)))
    preset = tmp / "fx/program-0.dsp"
    original_preset = preset.read_bytes()
    malformed = bytearray(original_preset)
    malformed[8] |= 1  # Reserved coefficient bit, valid outer DSPP header.
    preset.write_bytes(malformed)
    run("pack", spec, tmp / "invalid-preset", fail=True)
    assert not (tmp / "invalid-preset").exists()
    preset.write_bytes(original_preset)
    result = run("pack", spec, tmp / "pack")
    assert result["assets"][0]["markers"] == [dict(tick=32, text="A")]
    assert result == run("pack", spec, tmp / "again")
    assert [m["text"] for m in result["assets"][2]["markers"]] == ["start", "A", "B", "tail"]
    for bad in (-1, 3, True):
        spec.write_text(json.dumps(dict(assets=[dict(assets[2], markers=[dict(frame=bad, text="bad")])])))
        run("pack", spec, tmp / "bad", fail=True)
    # Delta offsets at the tempo and running-status events. Inserting
    # metadata must not change a single byte of native playback data.
    cues = [dict(offset=36, text="off"), dict(offset=22, text="tempo")]
    spec.write_text(json.dumps(dict(assets=[dict(assets[0], markers=cues)] + assets[1:])))
    marked = run("pack", spec, tmp / "marked")
    assert marked["sha256"] == result["sha256"]
    assert marked["assets"][0]["markers"] == [dict(cues[1], tick=0), dict(cues[0], tick=16),
                                              dict(tick=32, text="A")]
    for bad in ([dict(offset=23, text="status")], [dict(offset=1, text="header")], cues*2):
        spec.write_text(json.dumps(dict(assets=[dict(assets[0], markers=bad)])))
        run("pack", spec, tmp / "bad", fail=True)
    memory = result["memory"]
    assert memory["peak_bytes"] == memory["resident_bytes"] + 2*memory["largest_ring"]
    assert memory["resident_bytes"] == sum((a["bytes"]+31)&~31 for a in result["assets"][:2]) + 96
    spec.write_text(json.dumps(dict(assets=assets, budget={"limit_bytes": memory["peak_bytes"]})))
    run("pack", spec, tmp / "fits")
    spec.write_text(json.dumps(dict(assets=assets, budget={"limit_bytes": memory["peak_bytes"], "extra_bytes": 1})))
    run("pack", spec, tmp / "bad", fail=True)
    pack = tmp / "pack/sounds.ksp"
    assert run("preview", pack, "5", tmp / "mix")["clipped_samples"] == 2
    with wave.open(str(tmp / "mix/preview.wav")) as wav:
        assert wav.readframes(3) == struct.pack("<6h", 150, 150, 32767, 32767, 300, 300)
    assert run("preview", pack, "3", "--frames", "2", tmp / "ping")["frames"] == 2
    run("preview", pack, "1", tmp / "bad", fail=True)
    (tmp / "raw").write_bytes(struct.pack("<hh", 52, -124))
    (tmp / "ulaw").write_bytes(bytes([0, 128, 127, 255, 126, 254]))
    (tmp / "stereo").write_bytes(dls(2))
    def timed(rate, ticks):
        return mid[:12] + bytes([256-rate, ticks]) + mid[14:]
    (tmp / "smpte").write_bytes(timed(29, 80))
    special = [dict(id=1, name="MIC", type="capture", rate=8000, source="raw"),
               dict(id=2, name="STEREO", type="dls", source="stereo"),
               dict(id=3, name="SMPTE", type="midi", source="smpte"),
               dict(id=4, name="MIC8", type="capture", rate=8000, source="ulaw", encoding="ulaw")]
    spec.write_text(json.dumps(dict(assets=special)))
    report = run("pack", spec, tmp / "special")
    image = tmp / "special/sounds.ksp"
    run("preview", image, "4", tmp / "mic8")
    with wave.open(str(tmp / "mic8/preview.wav")) as wav:
        assert wav.readframes(6) == struct.pack("<6h", -32124, 32124, 0, 0, -8, 8)
    run("preview", image, "1", tmp / "record")
    with wave.open(str(tmp / "record/preview.wav")) as wav:
        assert wav.getframerate() == 8000 and wav.readframes(2) == (tmp / "raw").read_bytes()
    sys.path.insert(0, str(TOOL.parent))
    import instruments
    def articulation(*connections):
        content = b"".join(struct.pack("<4Hi", *c) for c in connections)
        return riff(b"LIST", b"lart" + riff(b"art1", struct.pack("<II", 8, len(connections)) + content))
    art = articulation((0, 0, 1, 0, -40 << 16), (0, 0, 4, 0, -500 << 16),
                       (1, 0, 4, 0, 500 << 16))
    stats = {}
    converted, _ = instruments.instruments(dls(gain=-20 << 16, art=art), report=stats)
    assert stats["unmapped_region_connections"] == 2
    assert all(z["volume"] == 128 and z["pan"] == 0
               for z in instruments.aica_bank.validate(converted)["zones"])
    assert stats["modulation"][0]["connections"] == [(1, 0, 4, 0, 500 << 16)]
    eg = articulation((0,0,0x206,0,0), (0,0,0x207,0,-1200 << 16),
                      (0,0,0x209,0,-2400 << 16), (0,0,0x20a,0,500 << 16),
                      (0,0,3,0,250 << 16))
    converted, _ = instruments.instruments(dls(art=eg))
    for z in instruments.aica_bank.validate(converted)["zones"]:
        assert (z["root_key"], z["fine_cents"]) == (58, 49)
        assert (z["attack"], z["decay1"], z["release"], z["decay_level"]) == (7,17,19,16)
    local = articulation((0, 0, 4, 0, 500 << 16))
    converted, _ = instruments.instruments(dls(gain=20 << 16, art=art, local=local), report=stats)
    assert stats["clamped_boost_regions"] == 2
    assert all(z["volume"] == 255 and z["pan"] == 255
               for z in instruments.aica_bank.validate(converted)["zones"])
    bad_art = riff(b"LIST", b"lart" + riff(b"art1", struct.pack("<II", 8, 1)))
    try:
        instruments.instruments(dls(art=bad_art))
        raise AssertionError("accepted truncated articulation")
    except ValueError as error:
        assert "articulation" in str(error)
    def binary(item):
        with image.open("rb") as stream:
            stream.seek(item["offset"])
            return stream.read(item["bytes"])
    ab = binary(report["assets"][1])
    bank = instruments.aica_bank.validate(ab)
    assert bank["version"] == 2 and [(z["layer"], z["pan"]) for z in bank["zones"]] == [(0,0),(1,255)]*2
    for sample, value in zip(bank["samples"], [11, -17]*2):
        assert ab[sample["offset"]:sample["offset"]+128] == struct.pack("<h", value)*64
    sequence = instruments.asq.inspect(binary(report["assets"][2]))["programs"][0]
    assert sequence["tpqn"] == 2400 and sequence["tempo_us"] == 1001000
    assert [e["kind"] for e in sequence["events"]] == ["midi", "midi", "midi", "end"]
    patterns = midi(track, bytes.fromhex("00ff060142 00903c40 103c00 00ff2f00"))
    patterns = patterns[:8] + b"\0\2" + patterns[10:]
    (tmp / "smpte").write_bytes(patterns)
    report = run("pack", spec, tmp / "patterns")
    image = tmp / "patterns/sounds.ksp"
    score = report["assets"][2]
    assert score["markers"] == [dict(program=0, tick=32, text="A"), dict(program=1, tick=0, text="B")]
    assert "snd_markers_p1_SMPTE" in (image.parent / "markers.h").read_text()
    assert [sum(e["delta"] for e in p["events"])
            for p in instruments.asq.inspect(binary(score))["programs"]] == [32, 16]
    assert instruments.score_patches([tmp / "smpte"], False) == {(0,2,0), (0,0,0)}
    second = 22 + len(track) + 8
    for fmt in (1, 2):
        smf = patterns[:9] + bytes([fmt]) + patterns[10:]
        _, markers = instruments.song(smf, byte_markers={second: "track two"})
        cue = next(m for m in markers if m.get("offset") == second)
        assert cue["tick"] == 0 and cue.get("program") == (1 if fmt == 2 else None)
    long_delta = midi(bytes.fromhex("8100903c40 00ff2f00"))
    _, markers = instruments.song(long_delta, byte_markers={22: "late"})
    assert markers == [dict(offset=22, tick=128, text="late")]
    for bad in (timed(27,80), timed(24,0), midi(bytes.fromhex("00f0027ef7 00ff2f00"))):
        (tmp / "smpte").write_bytes(bad)
        run("pack", spec, tmp / "bad", fail=True)
    special[2]["export_sysex"] = True
    spec.write_text(json.dumps(dict(assets=special)))
    (tmp / "smpte").write_bytes(midi(bytes.fromhex("00f0027ef7") + track))
    assert run("pack", spec, tmp / "meta")["assets"][2]["sysex"] == [dict(status=240, tick=0, payload="7ef7")]
    (tmp / "smpte").write_bytes(midi(bytes.fromhex("00f0037d0102 05f70203f7") + track))
    (tmp / "stereo").write_bytes(dls(art=articulation((1, 129, 3, 0, 1200 << 16))))
    run("pack", spec, tmp / "timed")
    spec.write_text(json.dumps(dict(assets=assets)))
    # Tempo and program changes tie the first note. The longest track
    # carries a marker after the last note. All native bytes must match.
    conductor = bytes.fromhex("00ff510307a120 20ff060141 00ff2f00")
    setup = bytes.fromhex("00c002 00ff2f00")
    notes = bytes.fromhex("00903c40 103c00 00ff2f00")
    (tmp / "song").write_bytes(midi(conductor, setup, notes))
    assert result == run("pack", spec, tmp / "multi")
    assert result["assets"][1]["payload_bytes"] == 128
    assert result["assets"][1]["patches"] == [dict(bank=0, program=2, drum=0)]
    (tmp / "drums").write_bytes(midi(bytes.fromhex("00b92003 00c905 00992440 10ff2f00")))
    assets[1].update(scores=["song", "drums"], gm_drums=True)
    spec.write_text(json.dumps(dict(assets=assets)))
    selected = run("pack", spec, tmp / "gm")
    assert selected["assets"][1]["payload_bytes"] == 256
    assert selected["assets"][1]["patches"][1] == dict(bank=3, program=5, drum=1)
    assets[1]["gm_drums"] = False
    spec.write_text(json.dumps(dict(assets=assets)))
    run("pack", spec, tmp / "bad", fail=True)  # requested melodic bank 3 is absent
    del assets[1]["scores"], assets[1]["gm_drums"]
    spec.write_text(json.dumps(dict(assets=assets)))
    assert run("pack", spec, tmp / "all")["assets"][1]["payload_bytes"] == 256
    (tmp / "song").write_bytes(midi(setup, bytes.fromhex("003c40 00ff2f00")))
    run("pack", spec, tmp / "bad", fail=True)  # no cross-track running status
    for invalid in (mid[:8] + b"\0\3" + mid[10:], midi(), midi(*[setup] * 129),
                    midi(setup, notes[:-4]), midi(setup, notes + notes)):
        (tmp / "song").write_bytes(invalid)
        run("pack", spec, tmp / "bad", fail=True)
    (tmp / "song").write_bytes(mid)
    (tmp / "bank").write_bytes(dls()[:-1])
    run("pack", spec, tmp / "bad", fail=True)
    (tmp / "bank").write_bytes(dls())
    (tmp / "song").write_bytes(mid[:-1])
    run("pack", spec, tmp / "bad", fail=True)
    spec.write_text('{"programs":[{"effect":"program","id":0,"steps":[{"bad":1}],"ring":0,"returns":[]}]}')
    run("dsp", spec, tmp / "bad", fail=True)
    for change in [dict(sources=[[32, 1]]*5), dict(sources=[[48, 1]]*4), dict(speakers=1)]:
        patch = dict(id=0, effect="spatial", sources=[[32, 1]]*4)
        patch.update(change)
        spec.write_text(json.dumps(dict(programs=[patch])))
        run("dsp", spec, tmp / "bad", fail=True)
    abk = ROOT / "utils/aica-bank-tool/native"
    asq = ROOT / "utils/aica-sequence-tool/native"
    arm = DC / "sound/arm"
    (tmp / "include/dc").mkdir(parents=True)
    (tmp / "include/dc/spu.h").write_text("typedef struct spu_transfer_request spu_transfer_request_t;\n")
    subprocess.run([*shlex.split(os.getenv("HOST_CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror", "-D__depr(x)=",
                    "-pthread", "-I", tmp / "include", "-I", Path(__file__).parent / "include",
                    "-I", ROOT / "tests/snd-dsp-test/include", "-I", ROOT / "addons/include", "-I", DC / "include",
                    "-I", ROOT / "utils/aica-dsp-tool", "-I", arm, "-I", abk, "-I", asq, "-I", TOOL.parent,
                    "-I", ROOT / "utils/aica-music-client",
                    Path(__file__).with_name("transport.c"),
                    arm / "aica_sequence.c", abk / "abk.c", asq / "asq.c",
                    "-I", tmp / "fx", "-I", tmp / "pack", "-I", tmp, Path(__file__).with_name("test.c"),
                    Path(__file__).with_name("controls.c"), Path(__file__).with_name("features.c"),
                    DC / "sound/snd_dsp_program.c", Path(__file__).with_name("mixer.c"),
                    *sorted((ROOT / "addons/libSND/src").glob("*.c")),
                    "-o", tmp / "test"], check=True)
    subprocess.run([tmp / "test", tmp / "pack/sounds.ksp"], check=True)
