#!/usr/bin/env python3
"""Mux six synthetic MPEG-1 pictures with a generated mono ADX test signal."""
import argparse
from pathlib import Path

PTS_WRAP = 1 << 33
SAMPLE_RATE = 44100
FRAMES = 22051
HEADER = 288


def pts(value):
    return bytes((0x21 | (((value >> 30) & 7) << 1), (value >> 22) & 255,
                  1 | (((value >> 15) & 127) << 1), (value >> 7) & 255,
                  1 | ((value & 127) << 1)))


def packet(code, payload):
    return b'\0\0\1' + bytes((code,)) + len(payload).to_bytes(2, 'big') + payload


def make_adx(frames):
    data = bytearray(HEADER)
    data[:20] = (b'\x80\0\x01\x1c\x03\x12\x04\x01'
                 + SAMPLE_RATE.to_bytes(4, 'big') + frames.to_bytes(4, 'big')
                 + b'\x01\xf4\x05\0')
    data[-6:] = b'(c)CRI'
    for group in range((frames + 31) // 32):
        data.extend((0, 1 + group % 13))
        data.extend(((group * 109 + lane * 71) ^ (group >> 3)) & 255
                    for lane in range(16))
    data.extend(b'\x80\x01\0\x0e' + b'\0' * 14)
    return data


def stereo_music(adx):
    """Pair the synthetic mono groups in opposite order for a stereo load test."""
    header = bytearray(adx[:HEADER])
    header[7] = 2
    groups = [adx[i:i + 18] for i in range(HEADER, len(adx) - 18, 18)]
    return header + b''.join(a + b for a, b in zip(groups, reversed(groups))) + adx[-18:]


def make_program(es, adx, alternate=None):
    starts = [offset for offset in range(len(es) - 5)
              if es[offset:offset + 4] == b'\0\0\1\0']
    if len(starts) != 6 or not es.startswith(b'\0\0\1\xb3'):
        raise ValueError('Expected six MPEG-1 pictures with one sequence header')
    indices = [(es[offset + 4] << 2) | (es[offset + 5] >> 6) for offset in starts]
    if indices != [0, 3, 1, 2, 5, 4]:
        raise ValueError(f'Expected reordered I/P/B pictures, got {indices}')
    if not es.endswith(b'\0\0\1\xb7'):
        es += b'\0\0\1\xb7'

    program = bytearray(b'\0\0\1\xba\x21\0\x01\0\x01\x80\x01\x01')
    program += packet(0xBB, bytes.fromhex('8001010021ff'))
    program += packet(0xBF, b'SofdecStream')
    for number, display_index in enumerate(indices):
        begin = starts[number] if number else 0
        end = starts[number + 1] if number + 1 < len(starts) else len(es)
        timing = b'\x0f' if display_index == 4 else pts(display_index * 3000)
        program += packet(0xE0, timing + es[begin:end])
        if number == 2:
            for offset in range(0, max(len(adx), len(alternate or b'')), 173):
                timing = b'\x0f' if offset else pts(PTS_WRAP - 3001)
                for code, track in enumerate((adx, alternate), 0xC0):
                    if track and offset < len(track):
                        program += packet(code, timing + track[offset:offset + 173])
    program += b'\0\0\1\xb9'
    program += b'\xff' * (-len(program) % 2048)
    return program


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('elementary_video', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--audio-frames', type=int, default=FRAMES)
    parser.add_argument('--stereo-music', action='store_true',
                        help='also write stereo/av.adx for the independent music player')
    parser.add_argument('--alternate-track', action='store_true',
                        help='also write tracks/av.sfd with a 32 kHz stereo C1 stream')
    args = parser.parse_args()
    if not 1 <= args.audio_frames <= FRAMES:
        parser.error(f'Expected 1..{FRAMES} audio frames')
    adx = make_adx(args.audio_frames)
    program = make_program(args.elementary_video.read_bytes(), adx)
    args.out.mkdir(parents=True, exist_ok=True)
    (args.out / 'av.sfd').write_bytes(program)
    (args.out / 'av.adx').write_bytes(adx)
    if args.alternate_track:
        other = stereo_music(make_adx(16001))
        other[8:12] = (32000).to_bytes(4, 'big')
        (args.out / 'tracks').mkdir(exist_ok=True)
        (args.out / 'tracks' / 'av.sfd').write_bytes(
            make_program(args.elementary_video.read_bytes(), adx, other))
    if args.stereo_music:
        (args.out / 'stereo').mkdir(exist_ok=True)
        (args.out / 'stereo' / 'av.adx').write_bytes(stereo_music(adx))


if __name__ == '__main__':
    main()
