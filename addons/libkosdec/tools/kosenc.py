#!/usr/bin/env python3
"""KOSenc • Host asset encoder for KOSdec. Never replaces an existing output."""
import argparse
import os
from pathlib import Path
import shutil
import signal
import struct
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from sfdmux import mux

HOME = Path(__file__).resolve().parent
SIZES = ('320x240', '480x336', '640x448', '640x480')
MOVIES = ('sfd', 'kvx', 'tm2x')


def run(*args):
    subprocess.run([str(a) for a in args], check=True, stdin=subprocess.DEVNULL)


def ff(*args):
    binary = os.getenv('KOSENC_FFMPEG') or (HOME / 'ffmpeg' if (HOME / 'ffmpeg').is_file()
                                           else shutil.which('ffmpeg'))
    if not binary:
        raise ValueError('set KOSENC_FFMPEG or install FFmpeg on PATH')
    run(binary, '-nostdin', '-hide_banner', '-v', 'error', '-xerror',
        '-protocol_whitelist', 'file,pipe', *args)


def audio(source, pcm, rate, channels, length=None):
    if source:
        ff('-i', source, '-map', '0:a:0', '-ar', rate, '-ac', channels, '-f', 's16le', pcm)
        if not pcm.stat().st_size:
            raise ValueError('empty audio stream')
    if length is not None:
        with pcm.open('ab') as stream:
            stream.truncate(length * channels * 2)
    return pcm.stat().st_size // (2 * channels)


def adx(pcm, out, rate, channels, samples):
    ff('-f', 's16le', '-ar', rate, '-ac', channels, '-i', pcm,
       '-c:a', 'adpcm_adx', '-f', 'adx', out)
    # The final block is padded to 32 samples. Keep the logical endpoint.
    with out.open('r+b') as stream:
        stream.seek(12)
        stream.write(struct.pack('>I', samples))


def ahx_length(frame):
    """Exclude Layer II ancillary data and byte padding (libAHX/src/frame.h)."""
    cursor = 32
    bits = int.from_bytes(frame, 'big')

    def take(width):
        nonlocal cursor
        cursor += width
        return (bits >> (len(frame) * 8 - cursor)) & ((1 << width) - 1)

    active = groups = 0
    for band, width in enumerate([4] * 4 + [3] * 7 + [2] * 19):
        code = take(width)
        if code:
            active += 1
            q = code + int(band >= 4 and code >= 3)
            groups += {1: 5, 2: 7, 3: 9, 4: 10}.get(q, 3 * (q - 1))
    scales = sum((3, 2, 1, 2)[take(2)] for _ in range(active))
    return (cursor + scales * 6 + 12 * groups + 7) // 8


def ahx(mp2, out, samples):
    with mp2.open('rb') as source, out.open('xb') as target:
        target.write(struct.pack('>HHBBBBIIHBB', 0x8000, 22, 16, 0, 0, 1,
                                 22050, samples, 0, 6, 0) + b'(c)CRI')
        for _ in range((samples + 1151) // 1152):
            head = source.read(4)
            if (len(head) != 4 or head[:2] != b'\xff\xf5' or
                    head[2] & 252 != 128 or head[3] >> 6 != 3):
                raise ValueError('expected 64 kbps 22050 Hz mono Layer II')
            size = 144 * 64000 // 22050 + ((head[2] >> 1) & 1)
            frame = head + source.read(size - 4)
            if len(frame) != size or (end := ahx_length(frame)) > size:
                raise ValueError('invalid Layer II allocation')
            target.write(b'\xff\xf5\xe0\xc0' + frame[4:end])
        if source.read(1):
            raise ValueError('unexpected extra Layer II frames')
        target.write(b'\x80\x01\x00\x0cAHXE(c)CRI\0\0')


def movie(a, temp, out):
    kind = a.format
    w, h = (640, 448) if kind == 'kvx' else map(int, a.size.split('x'))
    video, pcm = temp / 'video', temp / 'pcm'
    filt = (f'fps=30,scale={w}:{h}:force_original_aspect_ratio=decrease:force_divisible_by=2,'
            f'pad={w}:{h}:(ow-iw)/2:(oh-ih)/2,setsar=1,format=yuv420p')
    codec = 'rawvideo'
    opts = []
    if kind == 'sfd':
        codec = f'mpeg{a.mpeg}video'
        opts = ['-bf', a.b_frames, '-g', 15, '-b:v', f'{a.kbps}k']
        if a.mpeg == 2:
            opts += ['-seq_disp_ext', 1]
    ff('-i', a.inputs[0], '-map', '0:v:0', '-an', '-vf', filt, '-c:v', codec,
       '-threads', 1, *opts, '-f', codec, video)
    sound = None if a.silent else a.audio or a.inputs[0]
    if kind == 'sfd':
        payload = video.read_bytes()
        n = payload.count(b'\0\0\1\0')
        if not n:
            raise ValueError('empty movie')
        samples = audio(sound, pcm, 32000, 2, n * 32000 // 30)
        track = temp / 'track.adx'
        adx(pcm, track, 32000, 2, samples)
        out.write_bytes(mux(payload, track.read_bytes(), a.mpeg))
    else:
        n, extra = divmod(video.stat().st_size, w * h * 3 // 2)
        if not n or extra:
            raise ValueError('expected complete YUV420 frames')
        audio(sound, pcm, 48000, 2, n * 1600)
        if kind == 'kvx':
            run(HOME / 'kvxenc', video, pcm, out, '--color')
        else:
            run(HOME / 'dk4enc', pcm, temp / 'audio.dk4')
            run(HOME / 'tm2xenc', w, h, video, temp / 'audio.dk4', out)


def encode(a, temp, out):
    kind = a.format
    if kind in ('afs', 'acx'):
        run(HOME / kind, 'pack', out, *a.inputs)
    elif kind == 'san':
        run(HOME / 'sanenc', a.mode, out, *a.inputs)
    elif kind in MOVIES:
        movie(a, temp, out)
    else:
        if kind == 'adx':
            rate, channels = a.rate, 1 if a.mono else 2
        elif kind == 'ahx':
            rate, channels = 22050, 1
        else:
            rate, channels = (44100 if kind == 'mp2' else 48000), 2
        pcm = temp / 'pcm'
        samples = audio(a.inputs[0], pcm, rate, channels)
        if kind == 'adx':
            adx(pcm, out, rate, channels, samples)
        elif kind in ('dk3', 'dk4'):
            with pcm.open('ab') as stream:
                stream.truncate(((samples + 1599) // 1600) * 6400)
            run(HOME / 'dk4enc', *(['--dk3'] if kind == 'dk3' else []), pcm, out)
        else:
            mp2 = out if kind == 'mp2' else temp / 'audio.mp2'
            ff('-f', 's16le', '-ar', rate, '-ac', channels, '-i', pcm,
               '-c:a', 'mp2', '-b:a', '64k' if kind == 'ahx' else '192k', '-f', 'mp2', mp2)
            if kind == 'ahx':
                ahx(mp2, out, samples)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    sub = p.add_subparsers(dest='format', required=True)
    for kind in (*MOVIES, 'adx', 'ahx', 'mp2', 'dk3', 'dk4', 'san', 'afs', 'acx'):
        cmd = sub.add_parser(kind)
        cmd.add_argument('-o', '--output', type=Path, required=True)
        cmd.add_argument('inputs', type=Path, nargs='+' if kind in ('afs', 'acx', 'san') else 1)
        if kind in MOVIES:
            sound = cmd.add_mutually_exclusive_group()
            sound.add_argument('--audio', type=Path, help='override the first audio stream')
            sound.add_argument('--silent', action='store_true', help='generate a silent track')
        if kind in ('sfd', 'tm2x'):
            cmd.add_argument('--size', choices=SIZES, default=SIZES[0])
        if kind == 'sfd':
            cmd.add_argument('--mpeg', type=int, choices=(1, 2), default=1)
            cmd.add_argument('--b-frames', type=int, choices=(0, 1, 2), default=0)
            cmd.add_argument('--kbps', type=int, default=2000)
        if kind == 'adx':
            cmd.add_argument('--rate', type=int, choices=(22050, 32000, 44100, 48000), default=32000)
            cmd.add_argument('--mono', action='store_true')
        if kind == 'san':
            cmd.add_argument('--mode', choices=('opaque', 'translucent', 'add', 'alpha'), default='opaque')
    a = p.parse_args()
    if a.format == 'sfd' and (a.kbps <= 0 or (a.mpeg == 1 and a.b_frames)):
        p.error('use a positive bitrate and enable B pictures only with MPEG-2')
    try:
        a.inputs = [f.resolve(strict=True) for f in a.inputs]
        if getattr(a, 'audio', None):
            a.audio = a.audio.resolve(strict=True)
        for f in a.inputs + ([a.audio] if getattr(a, 'audio', None) else []):
            if not f.is_file():
                raise ValueError(f'expected a file: {f}')
        dest = a.output.absolute()
        if os.path.lexists(dest):
            raise FileExistsError(f'output already exists: {dest}')
        with tempfile.TemporaryDirectory(prefix='.kosenc-', dir=dest.parent) as work:
            staged = Path(work) / ('result.' + ('avi' if a.format == 'tm2x' else a.format))
            encode(a, Path(work), staged)
            if not staged.stat().st_size:
                raise ValueError('encoder produced no data')
            os.link(staged, dest)
        print(f'Wrote {dest} ({dest.stat().st_size:,} bytes)')
    except (OSError, ValueError, struct.error, subprocess.CalledProcessError) as exc:
        p.exit(1, f'KOSenc: {exc}\n')


def stop(signum, _frame):
    # A host job may stop its whole process group. Unwind the staging directory.
    raise SystemExit(128 + signum)


if __name__ == '__main__':
    signal.signal(signal.SIGTERM, stop)
    main()
