#!/usr/bin/env python3
# Copyright 2026 Insolent Construct.
#
# Author: Insolent Construct (insolentconstruct@gmail.com)
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
# THE SOFTWARE.
#
# See http://creativecommons.org/licenses/MIT/ for more information.
#
# -----------------------------------------------------------------------------
"""Checks what mutation_select picks, in a small disposable repository."""

import pathlib
import subprocess
import tempfile
import unittest

import mutation_select

CASES = [
    ('TestBackup', 'backup', 'beads/backup.cc', 'a', 'b'),
    ('TestUi', 'ui', 'beads/ui.cc', 'a', 'b'),
    ('TestPage', 'ui', 'beads/ui.cc', 'b', 'c'),
] + [('TestGain', 'gain', 'beads/gain.cc', 'a', 'b')] * 45
FILES = {
    'beads/ui.cc': '',
    'beads/test/backup_test.cc': '#include "beads/test/ui_test.cc"\n',
    'beads/test/ui_test.cc': 'int main() {\n  TestUi();\n}\n',
    'beads/test/gain_test.cc': '',
}


class SelectTest(unittest.TestCase):

  def setUp(self):
    directory = tempfile.TemporaryDirectory()
    self.addCleanup(directory.cleanup)
    self.root = pathlib.Path(directory.name)
    for path, text in FILES.items():
      self.write(path, text)
    for arguments in (['init', '-q'], ['add', '.'], ['-c', 'user.name=t',
        '-c', 'user.email=t@t', 'commit', '-q', '-m', 'base']):
      subprocess.run(['git'] + arguments, cwd=self.root, check=True)

  def write(self, path, text):
    (self.root / path).parent.mkdir(parents=True, exist_ok=True)
    (self.root / path).write_text(text)

  def select(self, path, text='// Changed.\n'):
    self.write(path, text)
    subprocess.run(['git', 'add', '-N', '.'], cwd=self.root, check=True)
    return mutation_select.select(self.root, 'HEAD', CASES)

  def test_any_source_change_needs_all_shards(self):
    for path in ('beads/ui.cc', 'beads/dsp/pvoc/phase_vocoder.cc',
        'beads/resources/waves.bin', 'beads/test/ui.mk'):
      with self.subTest(path):
        self.assertIsNotNone(self.select(path)[0])
        (self.root / path).write_text('')

  def test_documentation_selects_nothing(self):
    self.assertEqual(self.select('README.md'), (None, []))

  def test_deleted_call_in_main_selects_the_program(self):
    # ui_test.cc is part of the backup program too.
    self.assertEqual(self.select('beads/test/ui_test.cc',
        'int main() {\n}\n'), (None, [1, 2, 3]))

  def test_more_than_a_shard_needs_all_shards(self):
    self.assertIsNotNone(self.select('beads/test/gain_test.cc')[0])


if __name__ == '__main__':
  unittest.main()
