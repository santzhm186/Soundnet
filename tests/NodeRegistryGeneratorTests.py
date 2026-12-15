#!/usr/bin/env python3
"""Discovery and collision checks for independent node directories."""
import importlib.util
from pathlib import Path
import tempfile
import unittest

path=Path(__file__).resolve().parents[1]/'scripts/generate-node-registry.py'
spec=importlib.util.spec_from_file_location('generator',path)
generator=importlib.util.module_from_spec(spec)
spec.loader.exec_module(generator)

class DiscoveryTests(unittest.TestCase):
    def test_new_module_and_deterministic_order(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory)
            for folder,key in [('second','example.second'),('first','example.first')]:
                node=root/'nodes'/folder/'Node.hpp';node.parent.mkdir(parents=True)
                node.write_text('// soundnet-module: '+key+'\n',encoding='utf-8')
            text,count=generator.generate(root)
            self.assertEqual(count,2)
            self.assertLess(text.index('first/Node.hpp'),text.index('second/Node.hpp'))
            self.assertIn('nodes::first::module()',text)
    def test_optional_editor_discovery(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory)
            node=root/'nodes'/'example'/'Node.hpp';node.parent.mkdir(parents=True)
            node.write_text('// soundnet-module: example.widget\n',encoding='utf-8')
            (node.parent/'Editor.hpp').write_text('// optional UI module\n',encoding='utf-8')
            text=generator.generate_editors(root)
            self.assertIn('#include "example/Editor.hpp"',text)
            self.assertIn('nodes::example::editor',text)
            self.assertIn('"example.widget"',text)

    def test_platform_applies_to_both_includes_and_calls(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory)
            node=root/'nodes'/'unit'/'Node.hpp'
            node.parent.mkdir(parents=True)
            (node.parent/'Editor.hpp').touch()
            header='// soundnet-module: example.unit\n// 示例\n// soundnet-platform: '
            node.write_text(header+'macos\n',encoding='utf-8')
            for text in (generator.generate(root)[0],generator.generate_editors(root)):
                self.assertEqual(text.count('#if defined(__APPLE__)\n'),2)
                self.assertIn('#if defined(__APPLE__)\n#include "unit/',text)
                self.assertRegex(text,r'#if defined\(__APPLE__\)\n +.*nodes::unit::.*\n#endif')
            node.write_text(header+'invalid\n',encoding='utf-8')
            with self.assertRaises(ValueError):generator.generate(root)

    def test_duplicate_identity_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory)
            for folder in ['first','second']:
                node=root/'nodes'/folder/'Node.hpp';node.parent.mkdir(parents=True)
                node.write_text('// soundnet-module: example.duplicate\n',encoding='utf-8')
            with self.assertRaises(ValueError):generator.generate(root)
    def test_namespace_collision_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory)
            for folder,key in [('a-b','example.first'),('a_b','example.second')]:
                node=root/'nodes'/folder/'Node.hpp';node.parent.mkdir(parents=True)
                node.write_text('// soundnet-module: '+key+'\n',encoding='utf-8')
            with self.assertRaises(ValueError):generator.generate(root)

if __name__=='__main__':unittest.main()
