"""Cook a synthetic texture archive and embed it between two AFS members."""
from pathlib import Path
import json
import struct
import subprocess
import sys
import tempfile

converter = Path('../../utils/pvr-model-convert/pvr-model-convert').resolve()
encoder = Path('../../utils/pvrtex/pvrtex-libvq').resolve()
packer = Path('../../utils/pvrtex/pvm.py').resolve()
afs = Path('../../addons/libkosdec/libAFS/.build/host/afs').resolve()

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    header = struct.pack('<BBBHHBHHHHBB', 0, 0, 2, 0, 0, 0, 0, 0, 32, 32, 24, 32)
    pixels = bytes.fromhex('00ff00 0000ff ff0000 00ffff') * 256
    (root / 'grid.tga').write_bytes(header + pixels)
    specs = []
    for key, options in [('45:3', 'pal8bpp'), ('7', 'rgb565 -c 64'),
                         ('20:5', 'pal4bpp -c 16 -m'), ('46:2', 'pal8bpp -c 256 -m'),
                         ('19:4', 'pal4bpp'), ('2', 'rgb565'), ('72', 'rgb565 -c 256 -m')]:
        name = key.split(':')[0] + '.dt'
        subprocess.run([encoder, '-i', 'grid.tga', '-o', name, '-f', *options.split()],
                       cwd=root, check=True)
        specs.append(f'{key}={name}')
    subprocess.run([sys.executable, packer, 'all.pvm', *specs], cwd=root, check=True)
    # Compare raw encoder output independently of the runtime PVM reader.
    blob = (root / 'all.pvm').read_bytes()
    assert blob[:4] == b'PVMH'
    header = 8 + struct.unpack_from('<I', blob, 4)[0]
    assert blob[header:header+4] == b'KOSX'
    table = header + 16
    for i, key in enumerate((2, 7, 19, 20, 45, 46, 72)):
        row = table + 32 * i
        assert struct.unpack_from('<H', blob, row)[0] == key
        start, size = struct.unpack_from('<II', blob, row + 12)
        assert start % 32 == 0 and blob[start-16:start-12] == b"PVRT"
        encoded = (root / f'{key}.dt').read_bytes()
        assert blob[start:start + size] == encoded[32:32 + size]
        if key in (20, 46):
            # The PAL4 chain ends with four bytes of a shared vector.
            assert size == (16 * 8 + 86 if key == 20 else 256 * 8 + 171)
        if key in (19, 20, 45, 46):
            offset, count = struct.unpack_from('<IH', blob, row + 24)
            colors = (root / f'{key}.dt.pal').read_bytes()[8:]
            begin = offset
            assert blob[begin:begin + count * 4] == colors
    subprocess.run([sys.executable, packer, '--standard', 'basic.pvm',
                    '0=2.dt', '1:4=19.dt', '2:3=45.dt'], cwd=root, check=True)
    def listing(name):
        return json.loads(subprocess.check_output([encoder, '--pvm-list', name], cwd=root))
    assert len(listing('all.pvm')['textures']) == len(specs)
    assert listing('basic.pvm')['textures'][1]['status'] == 0x33
    image = (root / '2.dt').read_bytes()[32:]
    raw = struct.pack('<4sII4sIBB2xHH', b'GBIX', 4, 12345, b'PVRT',
                      len(image) + 8, 1, 1, 32, 32) + image
    (root / 'raw.pvr').write_bytes(raw)
    subprocess.run([sys.executable, packer, '--standard', 'raw.pvm', '0=raw.pvr'],
                   cwd=root, check=True)
    assert listing('raw.pvm')['textures'][0]['global_index'] == 12345
    for args in (['--standard', 'bad.pvm', '0:5=20.dt'], ['bad.pvm', '0=2.dt', '0=7.dt']):
        failed = subprocess.run([sys.executable, packer, *args], cwd=root, capture_output=True)
        assert failed.returncode == 2 and not (root / 'bad.pvm').exists()
    # Exercise both the packer and the importer, preserving model-list order.
    direct = [sys.executable, packer, '--direct', 'direct.pvm', *specs]
    subprocess.run(direct, cwd=root, check=True)
    verify = direct[:2] + ['--verify'] + direct[2:]
    subprocess.run(verify, cwd=root, check=True)
    path = root / 'direct.pvm'
    packed = path.read_bytes()
    assert len(packed) % 2048 == 0 and len(listing('direct.pvm')['textures']) == 7
    table = 8 + struct.unpack_from('<I', packed, 4)[0] + 16
    for i, key in enumerate((2, 7, 19, 20, 45, 46, 72)):
        start, size, span = struct.unpack_from('<III', packed, table + i * 32 + 12)
        assert start % 2048 == 0 and span == (size + 2047) & ~2047
        assert start + span <= len(packed) and packed[start-16:start-12] == b'PVRT'
        image = (root / f'{key}.dt').read_bytes()[32:32 + size]
        assert packed[start:start + size] == image
        pad = -size % 8 if key in (20, 46) else 0
        assert packed[start + size:start + size + pad] == image[-1:] * pad
        assert not any(packed[start + size + pad:start + span])
    changed = bytearray(packed)
    changed[start] ^= 1
    path.write_bytes(changed)
    assert subprocess.run(verify, cwd=root, capture_output=True).returncode == 2
    path.write_bytes(packed)
    plain = bytearray((root / 'basic.pvm').read_bytes())
    plain[12:50], plain[50:88] = plain[50:88], plain[12:50]
    (root / 'reversed.pvm').write_bytes(plain)
    subprocess.run([sys.executable, packer, '--index', 'reversed.pvm', '--direct',
                    'mapped.pvm'], cwd=root, check=True)
    assert [r['id'] for r in listing('mapped.pvm')['textures']] == [1, 0, 2]
    for mode, word, expected in ((0, 0xfc00, 0xffff0000), (1, 0x07e0, 0xff00ff00),
                                 (2, 0x1234, 0x11223344)):
        def chunk(tag, body):
            return struct.pack('<4sI', tag, len(body)) + body
        src = (chunk(b'PVMH', struct.pack('<HHHI', 0xd00, 1, 0, 4 << 26) + bytes(2)) +
               chunk(b'PVPL', struct.pack('<5H', mode, 4, 0, 1, word) + bytes(12)) +
               chunk(b'PVRT', struct.pack('<BB2xHH', 5, 5, 8, 8) + bytes(32)))
        (root / 'colors.pvm').write_bytes(src)
        name = f'colors-{mode}.pvm'
        subprocess.run([sys.executable, packer, '--index', 'colors.pvm', name], cwd=root,
                       check=True)
        raw = (root / name).read_bytes()
        row = 8 + struct.unpack_from('<I', raw, 4)[0] + 16
        color, = struct.unpack_from('<I', raw, row + 24)
        assert struct.unpack_from('<I', raw, color)[0] == expected
    for bad in (plain[:-1], plain[:50] + plain[12:50] + plain[88:], packed):
        (root / 'invalid.pvm').write_bytes(bad)
        assert subprocess.run([sys.executable, packer, '--index', 'invalid.pvm', 'bad.pvm'],
                              cwd=root, capture_output=True).returncode == 2
    (root / 'mesh.obj').write_text(
        'v -1 -1 0\nv 1 -1 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 0 1\n'
        'vn 0 0 1\nf 1/1/1 2/2/1 3/3/1\n')
    args = [converter, '--emit-asset', '--lz4-vertices', '--pvm', 'direct.pvm',
            '--texture-id', '7', 'mesh.obj', 'mesh.chk']
    subprocess.run(args, cwd=root, check=True)
    model = (root / 'mesh.chk').read_bytes()
    count, = struct.unpack_from('<I', model, 32)
    rows = [struct.unpack_from('<7IHH', model, 64 + i * 32) for i in range(count)]
    assert rows[0][7] == 1 and all(row[0] != 15 for row in rows)
    row, = [row for row in rows if row[0] == 18]
    start = row[2]
    assert not start % 2048 and row[3] == row[4] == len(packed) and not row[7]
    assert model[start:start + len(packed)] == packed
    for bad in ('3', '71'):
        args[-3] = bad
        assert subprocess.run(args, cwd=root, capture_output=True).returncode != 0
        assert (root / 'mesh.chk').read_bytes() == model
    subprocess.run([afs, 'pack', 'test.afs', 'grid.tga', 'all.pvm', 'basic.pvm', '7.dt',
                    'direct.pvm', 'mapped.pvm', 'mesh.chk'],
                   cwd=root, check=True)
    subprocess.run([afs, 'index', 'test.afs', 'archive-index.h', 'textures'],
                   cwd=root, check=True)
    data = (root / 'test.afs').read_bytes()
    outdir = Path(sys.argv[1]).parent
    (outdir / 'direct.pvm').write_bytes(packed)
    (outdir / 'test.afs').write_bytes(data)
    with Path(sys.argv[1]).open('w') as out:
        out.write((root / 'archive-index.h').read_text())
        print('static uint8_t disc[] = {', file=out)
        for i in range(0, len(data), 24):
            print(','.join(map(str, data[i:i + 24])) + ',', file=out)
        print('};', file=out)
