"""Cook a synthetic texture archive and embed it between two AFS members."""
from pathlib import Path
import json
import struct
import subprocess
import sys
import tempfile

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
    subprocess.run([afs, 'pack', 'test.afs', 'grid.tga', 'all.pvm', 'basic.pvm', '7.dt'],
                   cwd=root, check=True)
    subprocess.run([afs, 'index', 'test.afs', 'archive-index.h', 'textures'],
                   cwd=root, check=True)
    data = (root / 'test.afs').read_bytes()
    with Path(sys.argv[1]).open('w') as out:
        out.write((root / 'archive-index.h').read_text())
        print('static uint8_t disc[] = {', file=out)
        for i in range(0, len(data), 24):
            print(','.join(map(str, data[i:i + 24])) + ',', file=out)
        print('};', file=out)
