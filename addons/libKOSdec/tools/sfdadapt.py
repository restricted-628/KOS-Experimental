#!/usr/bin/env python3
"""Prepare matched closed-GOP MPEG-2 trials and select groups using player feedback."""
import argparse
from pathlib import Path
import subprocess

from sfdmux import mux

SEQUENCE = b'\0\0\1\xb3'
GROUP = b'\0\0\1\xb8'
PICTURE = b'\0\0\1\0'
END = b'\0\0\1\xb7'


def groups(data):
    """Each selectable unit must start a new sequence and a closed GOP."""
    parts = data.removesuffix(END).split(SEQUENCE)
    if parts[0] or len(parts) < 2:
        raise ValueError('missing initial sequence header')
    for part in parts[1:]:
        pos = part.find(GROUP)
        pictures = part.split(PICTURE)
        if (pos < 18 or pos + 8 > len(pictures[0]) or part.count(GROUP) != 1 or
                not part[pos+7] & 64 or part[pos+7] & 32 or END in part or
                len(pictures) < 2 or any(len(p) < 2 for p in pictures[1:]) or
                pictures[1][1] >> 3 & 7 != 1):
            raise ValueError('expected one intact closed GOP per sequence header')
        # Compare everything ahead of the GOP except the 18-bit rate.
        # Both trials use the same VBV size, sequence extensions and matrices.
        header = part[:4] + bytes([part[6] & 63]) + part[7:pos]
        key = (header, part[pos+4:pos+8],
               tuple(int.from_bytes(p[:2], 'big') >> 3 for p in pictures[1:]))
        yield key, SEQUENCE + part


def feedback(log, count):
    bins = []
    totals = []
    for line in log.splitlines():
        if line.startswith('SFD COST '):
            _, _, index, skipped = line.split()
            if int(index) != len(bins) or int(skipped) < 0:
                raise ValueError('missing, negative or repeated cost bin')
            bins.append(int(skipped))
        elif line.startswith('SFD PROFILE '):
            totals.append(tuple(map(int, line.split()[2:])))
    if (len(bins) != (count + 29) // 30 or totals != [(count, sum(bins))] or
            log.splitlines().count('QUEUE PASS') != 1):
        raise ValueError('need one complete passing profile matching the trial length')
    return bins


def select(detail, light, log, threshold):
    count = detail.count(PICTURE)
    bins = feedback(log, count)
    chosen = []
    start = 0
    # libSFD requires a stable sequence rate. Advertise the detail stream's
    # ceiling throughout, including at the entrance to a lighter group.
    ceiling = int.from_bytes(detail[8:11], 'big') >> 6
    sequence = None
    for (key, a), (other, b) in zip(groups(detail), groups(light), strict=True):
        if sequence is None:
            sequence = key[0]
        if key != other or key[0] != sequence:
            raise ValueError(f'unmatched GOP at picture {start}')
        if (int.from_bytes(a[8:11], 'big') >> 6 != ceiling or
                int.from_bytes(b[8:11], 'big') >> 6 > ceiling):
            raise ValueError(f'incompatible sequence bitrate at picture {start}')
        stop = start + len(key[2])
        # A bin covers 30 pictures except at EOF. Prorate bins split by a GOP.
        skips = 0.0
        for i in range(start // 30, (stop + 29) // 30):
            left, right = i * 30, min(count, i * 30 + 30)
            skips += bins[i] * (min(stop, right) - max(start, left)) / (right - left)
        rate = skips * 30 / (stop - start)
        use_light = rate > threshold and len(b) < len(a)
        chosen.append(a[:11] + b[11:] if use_light else a)
        print(f'{start:6d}..{stop-1:<6d} {rate:5.2f} skips/s '
              f'{"light" if use_light else "detail":6s} {len(chosen[-1])} video bytes')
        start = stop
    return b''.join(chosen) + END


def prepare(args):
    args.directory.mkdir(parents=True, exist_ok=True)
    audio = args.audio.read_bytes()
    for name, options in [('detail', ['-b:v', '1650k', '-maxrate:v', '2250k']),
                          ('light', ['-b:v', '1520k', '-maxrate:v', '1990k',
                                     '-b_qfactor', '1.65', '-b_qoffset', '2'])]:
        video = args.directory / (name + '.m2v')
        movie = video.with_suffix('.sfd')
        if movie.exists():
            raise FileExistsError(movie)
        subprocess.run([args.ffmpeg, '-v', 'warning', '-nostdin', '-threads', '2',
                        '-i', str(args.source), '-map', '0:v:0', '-an',
                        '-fps_mode', 'passthrough', '-c:v', 'mpeg2video', '-threads', '2',
                        '-pix_fmt', 'yuv420p', '-trellis', '1', '-mbd', 'rd',
                        '-mpv_flags', '+skip_rd', '-lmax', '12000', '-bf', '1',
                        '-g', str(args.gop), '-flags', '+cgop', '-sc_threshold', '1000000000',
                        '-i_qfactor', '0.65', '-i_qoffset', '0', '-bufsize:v', '1572864',
                        '-rc_init_occupancy', '1179648', *options, '-f', 'mpeg2video',
                        '-n', str(video)], check=True)
        data = video.read_bytes()
        list(groups(data))
        encoded = mux(data, audio, 2)
        with movie.open('xb') as out:
            out.write(encoded)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    make = commands.add_parser('prepare', help='encode both trial movies at the source size')
    make.add_argument('source', type=Path)
    make.add_argument('audio', type=Path)
    make.add_argument('directory', type=Path)
    make.add_argument('--ffmpeg', default='ffmpeg')
    make.add_argument('--gop', type=int, default=144)
    pick = commands.add_parser('select', help='use the detail playback log to choose closed GOPs')
    for arg in ('detail', 'light', 'audio', 'profile', 'output'):
        pick.add_argument(arg, type=Path)
    pick.add_argument('--max-skips', type=float, default=3, help='tolerated skips per second')
    args = parser.parse_args()
    try:
        if args.command == 'prepare':
            if not 3 <= args.gop <= 600:
                raise ValueError('GOP length must be 3..600')
            prepare(args)
            return
        if args.output.suffix.lower() != '.sfd' or not 0 <= args.max_skips <= 30:
            raise ValueError('use a .sfd output and a skip threshold from 0 to 30')
        video = select(args.detail.read_bytes(), args.light.read_bytes(),
                       args.profile.read_text(errors='replace'), args.max_skips)
        movie = mux(video, args.audio.read_bytes(), 2)
        with args.output.open('xb') as out:
            out.write(movie)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.error(str(exc))


if __name__ == '__main__':
    main()
