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
"""Checks which changes skip the mutation shards, in a disposable repository."""

import pathlib
import subprocess
import tempfile
import unittest

SCRIPT = pathlib.Path(__file__).resolve().with_name('mutation_needed.sh')


class MutationNeededTest(unittest.TestCase):

  def git(self, *arguments):
    subprocess.run(('git', '-c', 'user.name=t', '-c', 'user.email=t@t') +
        arguments, cwd=self.root, check=True)

  def needed(self, *paths):
    directory = tempfile.TemporaryDirectory()
    self.addCleanup(directory.cleanup)
    self.root = pathlib.Path(directory.name)
    self.git('init', '-q')
    self.git('commit', '-q', '--allow-empty', '-m', 'base')
    for path in paths:
      (self.root / path).parent.mkdir(parents=True, exist_ok=True)
      (self.root / path).write_text(path)
    self.git('add', '.')
    self.git('commit', '-q', '-m', 'change')
    return subprocess.run(['bash', str(SCRIPT), 'HEAD^1'], cwd=self.root,
        check=True, capture_output=True, text=True).stdout

  def test_only_markdown_skips_the_shards(self):
    self.assertEqual(self.needed('README.md', 'beads/build/docs/A.md',
        'caf\u00e9.md'),
        'full=false\n')

  def test_anything_else_runs_the_shards(self):
    for path in ('a.cc', 'a.h', 'a.py', 'a.mk', 'a.yml', 'a.txt', 'makefile',
        'a.md.cc'):
      with self.subTest(path):
        self.assertEqual(self.needed('README.md', path), 'full=true\n')

  def test_rings_source_alone_runs_the_shards(self):
    self.assertEqual(self.needed('rings/dsp/part.cc'), 'full=true\n')

  def test_the_workflow_leaves_no_change_to_a_paths_filter(self):
    workflow = SCRIPT.parents[2] / '.github/workflows/beads-mutation.yml'
    self.assertNotRegex(workflow.read_text(), r'(?m)^\s*paths(-ignore)?:')


if __name__ == '__main__':
  unittest.main()
