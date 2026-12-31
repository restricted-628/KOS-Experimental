"""Exercise the installed host directory against synthetic sources and KOSdec readers."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

encoder = Path(sys.argv[1]).resolve()
tools = encoder.parent
build = tools.parent
ffmpeg = os.getenv('KOSENC_FFMPEG') or (tools / 'ffmpeg' if (tools / 'ffmpeg').is_file()
                                       else shutil.which('ffmpeg'))


def run(*args, reject=False):
    job = subprocess.run(args, capture_output=True)
    if (job.returncode == 0) == reject or b'Traceback' in job.stderr:
        raise AssertionError((args, job.stderr, job.stdout[:100]))
    return job.stdout


def encode(kind, dest, *args, reject=False):
    run(sys.executable, '-B', encoder, kind, '-o', dest, *args, reject=reject)
    if not reject:
        assert dest.stat().st_size
    return dest


with tempfile.TemporaryDirectory(prefix='encoder test ') as tmp:
    root = Path(tmp)
    clip = root / 'test source.mkv'
    run(ffmpeg, '-v', 'error', '-f', 'lavfi', '-i', 'testsrc2=size=320x240:rate=30',
        '-f', 'lavfi', '-i', 'anoisesrc=duration=1:seed=37:amplitude=0.1', '-t', '0.7',
        '-c:v', 'ffv1', '-c:a', 'pcm_s16le', clip)
    adx = encode('adx', root / 'test.adx', clip)
    assert b'"compatible":true' in run(tools / 'adxcheck', adx)
    original = adx.read_bytes()
    assert int.from_bytes(original[12:16], 'big') == 22400
    encode('adx', adx, '--mono', clip, reject=True)
    assert adx.read_bytes() == original
    mono = encode('adx', root / 'mono.adx', '--mono', '--rate', '22050', clip)
    assert mono.read_bytes()[7] == 1
    assert b'"compatible":true' in run(tools / 'adxcheck', mono)
    ahx = encode('ahx', root / 'test.ahx', clip)
    assert b'AHX PARSER PASS' in run(build / 'enc-ahx-parser', ahx)
    mp2 = encode('mp2', root / 'test.mp2', clip)
    run(tools / 'mp2import', mp2, root / 'import.mp2')
    assert mp2.read_bytes() == (root / 'import.mp2').read_bytes()
    for kind, size in [('dk3', 1216), ('dk4', 1607)]:
        duck = encode(kind, root / ('test.' + kind), clip)
        assert duck.stat().st_size == 21 * size
        decoded = run(build / 'enc-duck/host/decode', kind, '2', str(size), duck)
        assert len(decoded) == 21 * 6400 and any(decoded)
    avi = encode('tm2x', root / 'test.avi', clip)
    run(build / 'enc-tm2x/host/decode', avi)
    kvx = encode('kvx', root / 'test.kvx', '--silent', clip)
    run(tools / 'kvxcheck', kvx)
    frame = root / 'still.png'
    run(ffmpeg, '-v', 'error', '-i', clip, '-frames:v', '1', '-pix_fmt', 'rgba', '-threads', '1', frame)
    san = encode('san', root / 'test.san', '--mode', 'alpha', frame, frame)
    assert san.read_bytes()[:16] == b'SAN 8\0\0\0YU0M\x02\0\0\0'
    for kind in ('afs', 'acx'):
        archive = encode(kind, root / ('test.' + kind), adx, ahx)
        folder = root / kind
        run(tools / kind, 'extract', archive, folder)
        assert {f.read_bytes() for f in folder.iterdir() if f.is_file()} >= {original, ahx.read_bytes()}
    for version, b, marker in [('1', '0', b'SofdecStream'), ('2', '0', b'KOSdecM2\x01'),
                               ('2', '2', b'KOSdecM2\x02')]:
        movie = encode('sfd', root / (version+b+'.sfd'), '--mpeg', version, '--b-frames', b,
                       '--audio', adx, clip)
        assert marker in movie.read_bytes() and movie.stat().st_size % 2048 == 0
    bad = root / 'bad.sfd'
    encode('sfd', bad, '--mpeg', '1', '--b-frames', '1', clip, reject=True)
    encode('sfd', bad, '--audio', frame, clip, reject=True)
    assert not bad.exists() and not list(root.glob('.kosenc-*'))
    print('KOSenc PASS: 11 formats, both SFD versions, no overwrite, failure cleanup')
