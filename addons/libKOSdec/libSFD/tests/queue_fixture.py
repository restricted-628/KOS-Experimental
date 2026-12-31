#!/usr/bin/env python3
"""Make legacy SFD fixtures or a single progressive KOSdec movie."""
import argparse
from pathlib import Path
import subprocess
import sys

from av_fixture import HEADER, make_adx, stereo_music

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
import sfdmux


def pictures(ffmpeg, source, count, bitrate, max_kbps=None, vbv_kib=40, mpeg2=False, b_frames=0):
    codec = "mpeg2video" if mpeg2 else "mpeg1video"
    metadata = ['-seq_disp_ext', '1'] if mpeg2 else []
    limits = []
    if max_kbps is not None:
        bits = vbv_kib * 8192
        limits = ['-maxrate:v', f'{max_kbps}k', '-bufsize:v', str(bits),
                  '-rc_init_occupancy', str(bits // 2)]
    data = subprocess.check_output([
        ffmpeg, '-loglevel', 'error', '-f', 'lavfi', '-i', source,
        '-frames:v', str(count), '-an', '-c:v', codec, '-bf', str(b_frames),
        '-g', '15', '-b:v', bitrate, *metadata, *limits, '-f', codec, '-'])
    return sfdmux.split_pictures(data, count)


def stereo(frames, reverse):
    track = stereo_music(make_adx(frames))
    track[8:12] = (32000).to_bytes(4, 'big')
    if reverse:
        for i in range(HEADER, len(track) - 18, 36):
            track[i:i+36] = track[i+18:i+36] + track[i:i+18]
    return track


def program(frames, step, tracks):
    return sfdmux.program(frames, step, tracks, HEADER)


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
    codec = parser.add_mutually_exclusive_group()
    for version in (1, 2):
        codec.add_argument(f'--mpeg{version}', dest='mpeg', action='store_const', const=version,
                           help=f'make wide.sfd with MPEG-{version} and stereo ADX at 30 fps')
    parser.add_argument('--grain', type=int, default=0, choices=range(101), metavar='0..100',
                        help='seeded temporal noise for high-rate stress tests')
    parser.add_argument('--video-kbps', type=int, default=2500,
                        help='main video target in decimal kbit/s (default 2500)')
    parser.add_argument('--max-video-kbps', type=int,
                        help='enable VBV rate control for the main movie')
    parser.add_argument('--vbv-kib', type=int,
                        help='main encoder VBV capacity in KiB (default 40 with a maximum)')
    parser.add_argument('--b-frames', type=int, choices=range(3), default=0,
                        help='maximum consecutive B pictures for --mpeg2 (default 0)')
    args = parser.parse_args()
    if args.b_frames and args.mpeg != 2:
        parser.error('--b-frames requires --mpeg2')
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
    step = 3000 if args.mpeg or args.qvga or args.vga or args.native448 or args.scaled336 else 3003
    size = ('640x480' if args.vga else '640x448' if args.native448 else
            '320x240' if args.qvga else '480x336')
    source = size + (':rate=30' if step == 3000 else ':rate=30000/1001')
    samples = n * step * 32000 // 90000
    pattern = f'testsrc2=size={source}'
    if args.grain:
        pattern += f',noise=alls={args.grain}:allf=t+u:all_seed=734'
    wide = pictures(args.ffmpeg, pattern, n,
                    f'{args.video_kbps}k', args.max_video_kbps, args.vbv_kib or 40,
                    args.mpeg == 2, args.b_frames)
    if args.mpeg:
        video = b''.join(wide)
        (args.out / 'wide.sfd').write_bytes(sfdmux.mux(video, stereo(samples, False), args.mpeg))
        (args.out / f'wide.m{args.mpeg}v').write_bytes(video)
        print(f'wide.sfd MPEG-{args.mpeg} {n} progressive pictures, {samples} stereo frames')
        raise SystemExit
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
