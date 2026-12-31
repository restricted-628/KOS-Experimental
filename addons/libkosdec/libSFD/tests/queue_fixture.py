#!/usr/bin/env python3
"""Make two synthetic multiplexed movies for the Dreamcast queue example."""
import argparse
from pathlib import Path
import re
import subprocess

from av_fixture import HEADER, make_adx, packet, pts, stereo_music


def pictures(ffmpeg, source, count, bitrate, max_kbps=None, vbv_kib=40):
    limits = []
    if max_kbps is not None:
        bits = vbv_kib * 8192
        limits = ['-maxrate:v', f'{max_kbps}k', '-bufsize:v', str(bits),
                  '-rc_init_occupancy', str(bits // 2)]
    data = subprocess.check_output([
        ffmpeg, '-loglevel', 'error', '-f', 'lavfi', '-i', source,
        '-frames:v', str(count), '-an', '-c:v', 'mpeg1video', '-bf', '0',
        '-g', '15', '-b:v', bitrate, *limits, '-f', 'mpeg1video', '-'])
    starts = [m.start() for m in re.finditer(b'\x00\x00\x01\x00', data)]
    if len(starts) != count:
        raise ValueError('unexpected picture count')
    if not data.endswith(b'\x00\x00\x01\xb7'):
        data += b'\x00\x00\x01\xb7'
    # Work backwards so the previous boundary still points to its picture.
    # Reusing a shifted boundary would attach the same sequence header
    # to every picture in a GOP, collapsing their packet timestamps.
    for i in range(count - 1, 0, -1):
        sequence = data.rfind(b'\x00\x00\x01\xb3', starts[i - 1], starts[i])
        if sequence >= 0:
            starts[i] = sequence
    starts[0] = 0
    starts.append(len(data))
    frames = [data[a:b] for a, b in zip(starts, starts[1:])]
    if any(f.count(b'\x00\x00\x01\x00') != 1 for f in frames):
        raise ValueError('expected one picture per timestamp')
    return frames


def stereo(frames, reverse):
    track = stereo_music(make_adx(frames))
    track[8:12] = (32000).to_bytes(4, 'big')
    if reverse:
        for i in range(HEADER, len(track) - 18, 36):
            track[i:i+36] = track[i+18:i+36] + track[i:i+18]
    return track


def program(frames, step, tracks):
    out = bytearray(b'\0\0\1\xba\x21\0\x01\0\x01\x80\x01\x01')
    out += packet(0xbb, bytes.fromhex('8001010021ff'))
    out += packet(0xbf, b'SofdecStream')
    previous = [0] * len(tracks)
    for i, picture in enumerate(frames):
        # Keep audio 1.6 seconds ahead of the video on the disc.
        end = HEADER + ((i + 49) * step * 1000 // 90000) * 36
        for j, track in enumerate(tracks):
            for offset in range(previous[j], min(len(track), end), 2016):
                stamp = pts(0) if not offset else b'\x0f'
                out += packet(0xc0 + j, stamp + track[offset:min(offset + 2016, end)])
            previous[j] = end
        for offset in range(0, len(picture), 2016):
            stamp = pts(i * step) if not offset else b'\x0f'
            out += packet(0xe0, stamp + picture[offset:offset + 2016])
    out += b'\0\0\1\xb9'
    out += b'\xff' * (-len(out) % 2048)
    return out


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('out', type=Path)
    parser.add_argument('--ffmpeg', default='ffmpeg')
    parser.add_argument('--seconds', type=int, default=12)
    size = parser.add_mutually_exclusive_group()
    size.add_argument('--qvga', action='store_true',
                      help='320x240 at exactly 30 fps for media-qvga')
    size.add_argument('--480x336', dest='scaled336', action='store_true',
                      help='480x336 at exactly 30 fps for media-480x336')
    size.add_argument('--640x448', dest='native448', action='store_true',
                      help='640x448 at exactly 30 fps for media-640x448')
    size.add_argument('--vga', action='store_true',
                      help='640x480 at exactly 30 fps for media-640x480')
    parser.add_argument('--grain', type=int, default=0, choices=range(101), metavar='0..100',
                        help='seeded temporal noise for high-rate stress tests')
    parser.add_argument('--video-kbps', type=int, default=2500,
                        help='main MPEG-1 target in decimal kbit/s (default 2500)')
    parser.add_argument('--max-video-kbps', type=int,
                        help='enable VBV rate control for the main movie')
    parser.add_argument('--vbv-kib', type=int,
                        help='main encoder VBV capacity in KiB (default 40 with a maximum)')
    args = parser.parse_args()
    if args.max_video_kbps is not None and args.max_video_kbps < args.video_kbps:
        parser.error('max-video-kbps must be at least video-kbps')
    if args.vbv_kib is not None and (args.max_video_kbps is None or args.vbv_kib <= 0):
        parser.error('vbv-kib requires a positive size and max-video-kbps')
    if args.video_kbps <= 0:
        parser.error('video-kbps must be positive')
    if not 4 <= args.seconds <= 300:
        parser.error('duration must be 4 to 300 seconds')
    args.out.mkdir(parents=True, exist_ok=True)
    n = args.seconds * 30
    step = 3000 if args.qvga or args.vga or args.native448 or args.scaled336 else 3003
    source = ('640x480:rate=30' if args.vga else
              '480x336:rate=30' if args.scaled336 else
              '640x448:rate=30' if args.native448 else
              '320x240:rate=30' if args.qvga else '480x336:rate=30000/1001')
    samples = n * step * 32000 // 90000
    pattern = f'testsrc2=size={source}'
    if args.grain:
        pattern += f',noise=alls={args.grain}:allf=t+u:all_seed=734'
    wide = pictures(args.ffmpeg, pattern, n,
                    f'{args.video_kbps}k', args.max_video_kbps, args.vbv_kib or 40)
    small = pictures(args.ffmpeg, 'testsrc=size=160x128:rate=30', n, '160k')
    tracks = [stereo(samples, False), stereo(samples - 1068, True)]
    (args.out / 'wide.sfd').write_bytes(program(wide, step, tracks))
    (args.out / 'small.sfd').write_bytes(program(small, 3000, []))
    seconds = n * step / 90000
    video_kbps = sum(map(len, wide)) * 0.008 / seconds
    mux_kbs = (args.out / 'wide.sfd').stat().st_size * 0.001 / seconds
    print(f'{n} pictures per movie, {samples} stereo frames, '
          f'main video {args.video_kbps} target / {video_kbps:.1f} actual kbit/s, '
          f'wide.sfd {mux_kbs:.1f} kB/s')
