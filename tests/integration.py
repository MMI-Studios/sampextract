"""End-to-end tests with original, generated tracker files (no song assets)."""
import errno
import json
import os
import pathlib
import struct
import subprocess
import sys
import tempfile
import unittest
import wave

EXE = pathlib.Path(sys.argv.pop(1)).resolve()
PCM8 = bytes([0, 32, 64, 127, 128, 192, 224, 0])


def put(buf, offset, fmt, *values):
    struct.pack_into('<' + fmt, buf, offset, *values)


def mod():
    data = bytearray(1084 + 1024)
    data[:20] = b'SampExtract fixture'.ljust(20, b'\0')
    data[20:42] = b'../CON:Kick?'.ljust(22, b'\0')
    struct.pack_into('>H', data, 42, len(PCM8) // 2)
    data[45] = 64
    struct.pack_into('>HH', data, 46, 1, 2)
    data[950] = 1
    data[1080:1084] = b'M.K.'
    return bytes(data) + PCM8


def s3m():
    data = bytearray(272)
    data[:28] = b'SampExtract S3M'.ljust(28, b'\0')
    data[28:30] = b'\x1a\x10'
    put(data, 32, 'HHHHHH', 1, 1, 1, 0, 0x1320, 1)
    data[44:48] = b'SCRM'
    data[48:52] = bytes([64, 6, 125, 0x80])
    data[64:96] = bytes([0]) + bytes([255]) * 31
    put(data, 97, 'HH', 7, 12)
    data[112] = 1
    put(data, 126, 'H', 17)
    put(data, 128, 'III', len(PCM8), 2, 6)
    data[140] = 64
    data[143] = 1
    put(data, 144, 'I', 8363)
    data[160:188] = b'S3M sample'.ljust(28, b'\0')
    data[188:192] = b'SCRS'
    put(data, 192, 'H', 64)
    return bytes(data) + PCM8


def xm():
    data = bytearray(336)
    data[:17] = b'Extended Module: '
    data[17:37] = b'SampExtract XM'.ljust(20, b'\0')
    data[37] = 0x1a
    data[38:58] = b'SampExtract tests'.ljust(20, b'\0')
    put(data, 58, 'HIHHHHHHHH', 0x104, 276, 1, 0, 1, 1, 1, 1, 6, 125)
    pattern = struct.pack('<IBHH', 9, 0, 64, 0)
    inst = bytearray(263)
    put(inst, 0, 'I', 263)
    inst[4:26] = b'XM instrument'.ljust(22, b'\0')
    put(inst, 27, 'HI', 1, 40)
    sample = bytearray(40)
    put(sample, 0, 'III', len(PCM8), 2, 4)
    sample[12:16] = bytes([64, 0, 2, 128])  # ping-pong loop
    sample[18:40] = b'XM sample'.ljust(22, b'\0')
    previous = 0
    delta = bytearray()
    for value in PCM8:
        delta.append((value - previous) & 255)
        previous = value
    return bytes(data) + pattern + bytes(inst) + bytes(sample) + bytes(delta)


def it(stereo=False):
    data = bytearray(384)
    data[:4] = b'IMPM'
    data[4:30] = b'SampExtract IT'.ljust(26, b'\0')
    put(data, 32, 'HHHHHHHH', 1, 0, 1, 1, 0x214, 0x214, 1, 0)
    data[48:54] = bytes([128, 48, 6, 125, 128, 0])
    data[64:128] = bytes([32]) * 64
    data[128:192] = bytes([64]) * 64
    put(data, 193, 'II', 208, 312)
    data[208:212] = b'IMPS'
    data[225:228] = bytes([64, 0x17 if stereo else 0x11, 64])
    data[228:254] = b'IT sample'.ljust(26, b'\0')
    data[254] = 1
    put(data, 256, 'IIIIIII', 5 if stereo else 8, 1, 4 if stereo else 6, 8363, 0, 0, 288)
    if stereo:
        # On disk, IT stores separate left/right channels; WAV must interleave.
        put(data, 288, '10h', -32768, -16384, 0, 16384, 32767, 30000, 15000, 0, -15000, -30000)
    else:
        data[288:296] = PCM8
    put(data, 312, 'HHI', 64, 64, 0)
    return bytes(data)


def compact(value):
    out = bytearray([value & 63])
    value >>= 6
    if value:
        out[0] |= 64
    while value:
        part = value & 127
        value >>= 7
        out.append(part | (128 if value else 0))
    return bytes(out)


def compressed_it():
    data = bytearray(it())
    data[226] |= 8
    previous = 0
    bits = 0
    for i, value in enumerate(PCM8):
        bits |= ((value - previous) & 255) << (9 * i)
        previous = value
    block = bits.to_bytes(9, 'little')
    data[288:299] = struct.pack('<H', len(block)) + block
    return bytes(data)


def umx(payload, kind='IT', version=64):
    data = bytearray(192)
    put(data, 0, '9I', 0x9e2a83c1, version, 0, 1, 64, 1, 96, 0, 80)
    name = kind.encode() + b'\0'
    if version >= 64:
        name = bytes([len(name)]) + name
    data[64:64 + len(name)] = name
    obj = bytes((8 if version < 40 else 0) + (16 if version < 60 else 0))
    obj += b'\0\0' + (bytes(4) if version > 61 else b'') + compact(len(payload)) + payload
    export = b'\0\0' + (bytes(4) if version >= 60 else b'') + b'\0' + bytes(4) + compact(len(obj)) + compact(192)
    data[96:96 + len(export)] = export
    return bytes(data) + obj


class Extraction(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='sampextract-test-')
        self.root = pathlib.Path(self.temp.name)

    def tearDown(self):
        self.temp.cleanup()

    def run_cli(self, *args, code=0):
        result = subprocess.run([str(EXE), *map(str, args)], capture_output=True, encoding='utf-8')
        self.assertEqual(result.returncode, code, result.stdout + result.stderr)
        return result

    def extract(self, name, content, *args):
        source = self.root / name
        source.write_bytes(content)
        self.run_cli('extract', source, *args)
        folder = self.root / (name + '.samples')
        manifest = json.loads((folder / 'manifest.json').read_text(encoding='utf-8'))
        return source, folder, manifest

    def test_formats_and_pcm(self):
        for name, content in [('song.mod', mod()), ('song.s3m', s3m()), ('song.xm', xm()),
                              ('song.it', it()), ('song.umx', umx(it()))]:
            with self.subTest(name=name):
                source, folder, manifest = self.extract(name, content)
                self.assertEqual(manifest['exported_samples'], 1)
                sample = manifest['samples'][0]
                with wave.open(str(folder / sample['file']), 'rb') as wav:
                    self.assertEqual((wav.getnchannels(), wav.getsampwidth(), wav.getframerate()), (1, 1, 8363))
                    self.assertEqual(wav.readframes(100), bytes(v ^ 128 for v in PCM8))
                self.assertTrue(sample['loop']['enabled'])
                raw = (folder / sample['file']).read_bytes()
                self.assertEqual(struct.unpack_from('<I', raw, 4)[0], len(raw) - 8)
                smpl = raw.index(b'smpl')
                self.assertEqual(struct.unpack_from('<II', raw, smpl + 52),
                                 (sample['loop']['start'], sample['loop']['end'] - 1))
                if name.endswith('.xm'):
                    self.assertEqual(struct.unpack_from('<I', raw, smpl + 48)[0], 1)
                if name.endswith('.mod'):
                    self.assertIn('CON_Kick', sample['file'])
                    self.assertNotIn('..', sample['file'])
                if name.endswith('.umx'):
                    self.assertEqual(manifest['container'], 'UMX')
                    self.assertIn('Impulse Tracker', manifest['module_type'])
                self.assertIn('Frames', self.run_cli('list', source).stdout)

    def test_stereo_16bit(self):
        _, folder, manifest = self.extract('stereo.it', it(True))
        sample = manifest['samples'][0]
        with wave.open(str(folder / sample['file']), 'rb') as wav:
            self.assertEqual((wav.getnchannels(), wav.getsampwidth(), wav.getnframes()), (2, 2, 5))
            self.assertEqual(struct.unpack('<10h', wav.readframes(5)),
                             (-32768, 30000, -16384, 15000, 0, 0, 16384, -15000, 32767, -30000))

    def test_compressed_it(self):
        _, folder, manifest = self.extract('compressed.it', compressed_it())
        with wave.open(str(folder / manifest['samples'][0]['file']), 'rb') as wav:
            self.assertEqual(wav.readframes(100), bytes(v ^ 128 for v in PCM8))

    def test_odd_length_pcm_padding(self):
        data = bytearray(it())
        put(data, 256, 'I', 7)
        _, folder, manifest = self.extract('odd.it', data)
        raw = (folder / manifest['samples'][0]['file']).read_bytes()
        self.assertEqual(struct.unpack_from('<I', raw, 40)[0], 7)
        self.assertEqual(raw[44:51], bytes(v ^ 128 for v in PCM8[:7]))
        self.assertEqual(raw[51], 0)
        self.assertEqual(raw[52:56], b'smpl')

    def test_tuning_and_empty_slots(self):
        data = bytearray(mod())
        data[44] = 1  # MOD finetune: one eighth of a semitone
        _, _, manifest = self.extract('tuned.mod', data)
        self.assertEqual(manifest['samples'][0]['wav_rate_hz'], 8424)
        self.assertEqual(manifest['samples'][0]['instrument_references'][0]['finetune_128ths'], 16)
        self.assertTrue(all(s['status'] == 'empty' and s['file'] is None for s in manifest['samples'][1:]))

    def test_umx_wrappers(self):
        for kind, content in [('MOD', mod()), ('S3M', s3m()), ('XM', xm())]:
            with self.subTest(kind=kind):
                _, _, manifest = self.extract(kind + '.umx', umx(content, kind))
                self.assertEqual(manifest['exported_samples'], 1)
                self.assertEqual(manifest['container'], 'UMX')

    def test_umx_versions_and_invalid_bounds(self):
        for version in (35, 40, 61, 62, 69):
            _, _, manifest = self.extract(str(version) + '.umx', umx(it(), version=version))
            self.assertEqual(manifest['exported_samples'], 1)
        damaged = bytearray(umx(it()))
        put(damaged, 24, 'I', 0xffffffff)
        source = self.root / 'bad.umx'
        source.write_bytes(damaged)
        self.run_cli('extract', source, code=1)
        self.assertFalse((self.root / 'bad.umx.samples').exists())

    def test_override_unicode_and_no_overwrite(self):
        source, folder, manifest = self.extract('音楽.it', it(), '--rate', 22050)
        self.assertEqual(manifest['source'], str(source))
        self.assertEqual(manifest['source_encoding'], 'UTF-8')
        self.assertEqual(bytes.fromhex(manifest['source_bytes_hex']), str(source).encode('utf-8'))
        self.assertEqual(manifest['samples'][0]['wav_rate_hz'], 22050)
        before = (folder / 'manifest.json').read_bytes()
        self.run_cli('extract', source, code=1)
        self.assertEqual((folder / 'manifest.json').read_bytes(), before)

    @unittest.skipIf(os.name == 'nt', 'Windows paths use Unicode, not arbitrary filename bytes')
    def test_non_utf8_source_path(self):
        raw_path = os.fsencode(self.root) + b'/caf\xe9.it'
        try:
            source = open(raw_path, 'wb')
        except OSError as error:
            if error.errno == errno.EILSEQ:
                self.skipTest('Filesystem rejects non-UTF-8 filenames')
            raise
        with source:
            source.write(it())
        output = self.root / 'extracted'
        # Capture bytes: terminal output intentionally retains the native path.
        result = subprocess.run([os.fsencode(EXE), b'extract', raw_path, b'-o', os.fsencode(output)],
                                capture_output=True)
        self.assertEqual(result.returncode, 0, repr(result.stdout + result.stderr))
        manifest = json.loads((output / 'manifest.json').read_text(encoding='utf-8'))
        self.assertEqual(manifest['source'], raw_path.decode('latin-1'))
        self.assertEqual(manifest['source_encoding'], 'Latin-1 fallback')
        self.assertEqual(bytes.fromhex(manifest['source_bytes_hex']), raw_path)
        self.assertEqual(manifest['exported_samples'], 1)

    def test_batch_and_failure(self):
        inputs = self.root / 'inputs'
        nested = inputs / 'nested'
        nested.mkdir(parents=True)
        (inputs / 'same.mod').write_bytes(mod())
        (inputs / 'same.it').write_bytes(it())
        (nested / 'same.IT').write_bytes(it())
        (inputs / 'broken.xm').write_bytes(b'not a module')
        (inputs / 'ignored.txt').write_text('ignore')
        output = self.root / 'output'
        result = self.run_cli('extract', inputs, '-r', '-o', output, code=1)
        self.assertIn('3 file(s), 1 failed', result.stdout)
        self.assertEqual(len(list(output.rglob('manifest.json'))), 3)
        self.assertFalse((output / 'broken.xm.samples').exists())

    def test_invalid_arguments_and_input(self):
        self.run_cli('--help')
        self.run_cli('--version')
        self.run_cli('extract', code=2)
        self.run_cli('extract', 'absent', '--rate', '-1', code=2)
        self.run_cli('list', 'absent', '--output', 'anything', code=2)
        self.run_cli('extract', self.root / 'absent', code=1)
        self.run_cli('extract', self.root, code=1)


if __name__ == '__main__':
    unittest.main()
