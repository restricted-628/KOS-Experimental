#!/usr/bin/env python3
"""Mux 30 fps MPEG-1 or progressive MPEG-2 video and 32 kHz stereo ADX into SFD."""
import argparse
from pathlib import Path
import re


def pts(value, prefix=2):
    return bytes(((prefix << 4) | 1 | (((value >> 30) & 7) << 1), (value >> 22) & 255,
                  1 | (((value >> 15) & 127) << 1), (value >> 7) & 255,
                  1 | ((value & 127) << 1)))


def packet(code, payload):
    return b'\0\0\1' + bytes((code,)) + len(payload).to_bytes(2, 'big') + payload


def split_pictures(data, count):
    starts = [m.start() for m in re.finditer(b'\x00\x00\x01\x00', data)]
    if not starts or len(starts) != count:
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


def presentation_order(kinds):
    """Assign display indices while keeping the elementary stream in coding order."""
    order = [0] * len(kinds)
    pending = 0
    for i in range(1, len(kinds)):
        if kinds[i] == 3:
            if not pending:
                raise ValueError(f'B-picture {i} lacks a second reference')
            order[i] = i - 1
        else:
            order[pending] = i - 1
            pending = i
    order[pending] = len(kinds) - 1
    return order


def program(frames, step, tracks, header, mpeg2=False, order=None):
    out = bytearray(b'\0\0\1\xba\x21\0\x01\0\x01\x80\x01\x01')
    out += packet(0xbb, bytes.fromhex('8001010021ff'))
    marker = b'KOSdecM2\x02' if order is not None else b'KOSdecM2\x01'
    out += packet(0xbf, marker if mpeg2 else b'SofdecStream')
    previous = [0] * len(tracks)
    for i, picture in enumerate(frames):
        # Keep audio 1.6 seconds ahead of the video on the disc.
        end = header + ((i + 49) * step * 1000 // 90000) * 36
        for j, track in enumerate(tracks):
            for offset in range(previous[j], min(len(track), end), 2016):
                stamp = pts(0) if not offset else b'\x0f'
                out += packet(0xc0 + j, stamp + track[offset:min(offset + 2016, end)])
            previous[j] = end
        for offset in range(0, len(picture), 2016):
            if offset:
                stamp = b'\x0f'
            elif order is None:
                stamp = pts(i * step)
            else:
                # Decode the first reference one picture before PTS zero
                # in the 33-bit clock domain. Keep the audio origin at zero.
                stamp = pts(order[i] * step, 3) + pts((i - 1) * step, 1)
            out += packet(0xe0, stamp + picture[offset:offset + 2016])
    out += b'\0\0\1\xb9'
    out += b'\xff' * (-len(out) % 2048)
    return out


def mux(video, adx, mpeg=None):
    """Package already encoded streams. Keep both elementary payloads intact."""
    seq = b'\0\0\1\xb3'
    ext = b'\0\0\1\xb5'
    pic = b'\0\0\1\0'
    count = video.count(pic)
    if not count or len(video) < 22 or not video.startswith(seq):
        raise ValueError('expected an MPEG video elementary stream')
    detected = 2 if video[12:16] == ext else 1
    if mpeg is not None and mpeg != detected:
        raise ValueError('requested MPEG version conflicts with the sequence header')
    mpeg2 = detected == 2
    frames = split_pictures(video, count)
    shape = video[4:8]
    dims = int.from_bytes(shape[:3], 'big')
    if (dims >> 12, dims & 4095) not in ((320, 240), (480, 336), (640, 448), (640, 480)):
        raise ValueError('use a supported macroblock-aligned movie size')
    if shape[3] & 15 != 5:
        raise ValueError('expected exactly 30 fps')
    kinds = []
    for i, frame in enumerate(frames):
        if len(frame) >= 98304 - 128:
            raise ValueError(f'picture {i} exceeds the example coded buffer')
        if frame.startswith(seq):
            if len(frame) < 12 or frame[4:8] != shape or frame[11] & 3:
                raise ValueError(f'unsupported sequence at picture {i}')
            if mpeg2 and (len(frame) < 22 or frame[12:16] != ext or
                    frame[16] >> 4 != 1 or frame[17] & 15 != 10 or
                    frame[18] & 224 or not frame[19] & 1 or frame[21] & 127):
                raise ValueError(f'unsupported sequence at picture {i}')
        at = frame.index(pic)
        if len(frame) < at + 8:
            raise ValueError(f'truncated picture {i}')
        kind = (frame[at + 5] >> 3) & 7
        if not 1 <= kind <= (3 if mpeg2 else 2) or (not i and kind != 1):
            raise ValueError(f'unsupported picture type or missing initial I at picture {i}')
        kinds.append(kind)
        if not mpeg2:
            if ext in frame:
                raise ValueError(f'unexpected MPEG-2 extension at picture {i}')
            continue
        e = frame.find(ext, at + 4)
        if (e != at + (8 if kind == 1 else 9) or
                e + 9 > len(frame) or frame[e+4] >> 4 != 8 or
                frame[e+6] & 15 != 3 or frame[e+7:e+9] != b'\x41\x80' or
                frame.find(ext, e + 4) >= 0):
            raise ValueError(f'unsupported coding mode at picture {i}')
        for direction in range(kind - 1):
            horizontal = frame[e+4+direction] & 15
            vertical = frame[e+5+direction] >> 4
            if not 1 <= horizontal <= 7 or not 1 <= vertical <= 7:
                raise ValueError(f'unsupported motion range at picture {i}')
    order = presentation_order(kinds) if 3 in kinds else None
    if order is not None:
        group = 0
        for i, frame in enumerate(frames):
            at = frame.index(pic)
            if b'\x00\x00\x01\xb8' in frame[:at]:
                group = i
            temporal = int.from_bytes(frame[at+4:at+6], 'big') >> 6
            if temporal != (order[i] - group) % 1024:
                raise ValueError(f'unexpected temporal reference at picture {i}')
    header = int.from_bytes(adx[2:4], 'big') + 4
    samples = count * 32000 // 30
    if (adx[:2] != b'\x80\0' or adx[4:12] != bytes.fromhex('0312040200007d00') or
            not 24 <= header <= 2048 or adx[header-6:header] != b'(c)CRI' or
            adx[-18:-16] != b'\x80\x01' or len(adx) != header + ((samples+31)//32)*36 + 18):
        raise ValueError('expected matching 32 kHz stereo ADX with 18-byte blocks and trailer')
    # FFmpeg can report the padded block count. Trim only the last block.
    stated = int.from_bytes(adx[12:16], 'big')
    if not samples <= stated <= ((samples+31)//32)*32:
        raise ValueError('ADX duration does not match video')
    adx = adx[:12] + samples.to_bytes(4, 'big') + adx[16:]
    return program(frames, 3000, [adx], header, mpeg2, order)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--mpeg', type=int, choices=(1, 2),
                        help='require a specific video version (default: detect from input)')
    parser.add_argument('video', type=Path)
    parser.add_argument('audio', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    try:
        if args.output.suffix.lower() != '.sfd':
            raise ValueError('use a .sfd output path')
        movie = mux(args.video.read_bytes(), args.audio.read_bytes(), args.mpeg)
        with args.output.open('xb') as out:
            out.write(movie)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
