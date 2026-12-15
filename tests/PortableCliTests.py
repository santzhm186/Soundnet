"""End-to-end checks using the same paths and project a musician opens."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest


cli, example = map(Path, sys.argv[1:])


class PortableCliTests(unittest.TestCase):
    def invoke(self, *arguments, ok=True):
        run = subprocess.run([cli, *arguments], capture_output=True, timeout=30)
        if ok:
            self.assertEqual(run.returncode, 0, run.stderr)
        else:
            self.assertIn(run.returncode, (1, 2), run.stderr)
            self.assertTrue(run.stderr)
        return run.stdout

    def test_project_to_wav(self):
        self.assertIn(b'9 nodes, 8 edges', self.invoke('--validate', example))
        with tempfile.TemporaryDirectory(prefix='Soundnet 编曲 ') as folder:
            project = Path(folder) / '三声部 🎹.json'
            target = Path(folder) / '导出 音频.wav'
            document = json.loads(example.read_text(encoding='utf-8'))
            document['version'] = 6
            settings = next(n for n in document['nodes'] if n['nodeKey'] == 'soundnet.project-settings')
            settings['parameters'] = {'project.sampleRate': 44100, 'project.exportBits': 32}
            project.write_text(json.dumps(document), encoding='utf-8')
            for options, rate, bits in [((), 44100, 32), (('48000', '24'), 48000, 24)]:
                self.invoke('--export', project, target, '0.5', *options)
                data = target.read_bytes()
                self.assertEqual(data[:4], b'RIFF')
                self.assertEqual(struct.unpack_from('<HHI', data, 20), (3 if bits == 32 else 1, 2, rate))
                self.assertEqual(struct.unpack_from('<H', data, 34)[0], bits)
                self.assertEqual(len(data), 44 + (rate // 2) * 2 * (bits // 8))
                self.assertTrue(any(data[44:]))
                self.assertIn(f'{rate // 2} frames'.encode(), self.invoke('--inspect-wav', target))

    def test_failed_commands_preserve_files(self):
        with tempfile.TemporaryDirectory() as folder:
            project = Path(folder) / 'project.json'
            target = Path(folder) / 'existing.wav'
            target.write_bytes(b'keep')
            project.write_bytes(example.read_bytes())
            self.invoke('--export', project, project, '1', ok=False)
            self.assertEqual(project.read_bytes(), example.read_bytes())
            for invalid in [('nan',), ('1second',), ('0.1', 'inf'), ('0.1', '48000', '24x'),
                            ('0.1', '48000', '20')]:
                self.invoke('--render-demo', target, *invalid, ok=False)
            project.write_text(json.dumps({'version': 6, 'edges': [], 'nodes': [
                {'id': 1, 'x': 0, 'y': 0, 'nodeKey': 'missing.instrument', 'parameters': {}}
            ]}), encoding='utf-8')
            self.invoke('--validate', project, ok=False)
            self.invoke('--export', project, target, '1', ok=False)
            self.assertEqual(target.read_bytes(), b'keep')


if __name__ == '__main__':
    unittest.main(argv=[sys.argv[0]])
