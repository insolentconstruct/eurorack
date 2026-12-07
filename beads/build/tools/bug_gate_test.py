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
"""Test the release bug gate through its command-line interface."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


REPO = 'insolentconstruct/eurorack'
URL = f'https://github.com/{REPO}/issues/'
BUG = {'number': 420, 'title': 'Oliverb sustain', 'url': f'{URL}420'}
GATE = Path(__file__).with_name('bug_gate.py')


class BugGateTest(unittest.TestCase):
  def setUp(self):
    temp = tempfile.TemporaryDirectory()
    self.addCleanup(temp.cleanup)
    self.root = Path(temp.name)
    self.summary = self.root / 'summary'
    self.output = self.root / 'output'
    self.env = dict(os.environ,
                    GITHUB_STEP_SUMMARY=str(self.summary),
                    GITHUB_OUTPUT=str(self.output))
    self.env.pop('APPROVED_BUG_LIST', None)

  def run_gate(self, data, *options):
    return subprocess.run(
        [sys.executable, str(GATE), 'drizzlet-test', *options],
        input=data, env=self.env, capture_output=True, text=True)

  def test_no_open_bugs(self):
    result = self.run_gate('[]')
    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    self.assertIn('None.', result.stdout)

  def test_open_bugs_block_approval_and_are_listed(self):
    another = {'number': 53, 'title': 'Rate change', 'url': f'{URL}53'}
    result = self.run_gate(json.dumps([BUG, another]), '--record-approval')
    self.assertEqual(result.returncode, 1)
    report = self.summary.read_text(encoding='utf-8')
    self.assertEqual(report, result.stdout)
    self.assertIn('A release requires zero open bugs.', report)
    for bug in (BUG, another):
      self.assertIn(f"- #{bug['number']} {bug['title']} ({bug['url']})", report)
    self.assertFalse(self.output.exists())

  def test_malformed_input(self):
    for data in ('', '[', '{}', '[{}]', json.dumps([dict(BUG, number=True)])):
      with self.subTest(data=data):
        result = self.run_gate(data, '--record-approval')
        self.assertEqual(result.returncode, 1)
        self.assertIn('Release bug gate', result.stderr)
        self.assertFalse(self.output.exists())

  def test_approval_covers_the_reviewed_list(self):
    result = self.run_gate('[]', '--record-approval')
    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    key, digest = self.output.read_text(encoding='utf-8').strip().split('=')
    self.assertEqual(key, 'bug-list')
    self.env['APPROVED_BUG_LIST'] = digest
    result = self.run_gate('[]')
    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    self.env['APPROVED_BUG_LIST'] = 'different-digest'
    result = self.run_gate('[]')
    self.assertEqual(result.returncode, 1)
    self.assertIn('The open bug list changed', result.stdout)

  def test_issue_limit(self):
    bugs = [dict(BUG, number=n, url=f'{URL}{n}') for n in range(1, 501)]
    result = self.run_gate(json.dumps(bugs), '--record-approval')
    self.assertEqual(result.returncode, 1)
    self.assertIn('The query reached its 500-issue limit.', result.stdout)
    self.assertFalse(self.output.exists())


if __name__ == '__main__':
  unittest.main()
