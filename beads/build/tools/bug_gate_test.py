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
PULL = f'https://github.com/{REPO}/pull/'
BUG = {'number': 420, 'title': 'Oliverb sustain', 'html_url': f'{URL}420',
       'labels': [{'name': 'bug'}]}
PEAKS = {'number': 90, 'title': 'Peaks ramp', 'html_url': f'{URL}90',
         'labels': [{'name': 'bug'}, {'name': 'other-module'}]}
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

  def run_gate(self, data, *options, again=None):
    # publish.sh sends two reads of the pages.
    return subprocess.run(
        [sys.executable, str(GATE), 'drizzlet-test', *options],
        input=f'[{data},{data if again is None else again}]', env=self.env,
        capture_output=True, text=True)

  def test_no_open_bugs(self):
    result = self.run_gate('[[]]')
    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    self.assertIn('None.', result.stdout)

  def test_open_bugs_block_approval_and_are_listed(self):
    another = {'number': 53, 'title': 'Rate change', 'html_url': f'{URL}53',
               'labels': [{'name': 'bug'}, {'name': 'tuneup'}]}
    result = self.run_gate(json.dumps([[BUG, another]]), '--record-approval')
    self.assertEqual(result.returncode, 1)
    report = self.summary.read_text(encoding='utf-8')
    self.assertEqual(report, result.stdout)
    self.assertIn('A release requires zero open Drizzlet bugs.', report)
    for bug in (BUG, another):
      self.assertIn(f"- #{bug['number']} ` {bug['title']} ` ({bug['html_url']})",
                    report)
    self.assertFalse(self.output.exists())

  def test_other_module_bugs_are_listed_but_do_not_gate(self):
    result = self.run_gate(json.dumps([[PEAKS]]), '--record-approval')
    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    self.assertIn('Open bugs:\n\nNone.', result.stdout)
    self.assertIn('labelled other-module, not gating:\n\n'
                  f"- #90 ` Peaks ramp ` ({URL}90)", result.stdout)
    self.assertTrue(
        self.output.read_text(encoding='utf-8').startswith('bug-list='))

  def test_other_module_bug_does_not_hide_a_drizzlet_bug(self):
    result = self.run_gate(json.dumps([[PEAKS, BUG]]), '--record-approval')
    self.assertEqual(result.returncode, 1)
    self.assertIn('A release requires zero open Drizzlet bugs.', result.stdout)
    self.assertIn(f"Open bugs:\n\n- #420 ` Oliverb sustain ` ({URL}420)",
                  result.stdout)
    self.assertFalse(self.output.exists())

  def test_approval_covers_only_the_summary(self):
    result = self.run_gate(json.dumps([[PEAKS]]), '--record-approval')
    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    self.env['APPROVED_BUG_LIST'] = self.output.read_text(
        encoding='utf-8').strip().split('=')[1]
    relabelled = dict(PEAKS, labels=[*PEAKS['labels'], {'name': 'tuneup'}])
    result = self.run_gate(json.dumps([[relabelled]]))
    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    result = self.run_gate(json.dumps([[dict(PEAKS, title='Peaks EG')]]))
    self.assertEqual(result.returncode, 1)
    self.assertIn('The open bug list changed', result.stdout)

  def test_titles_are_literal(self):
    titles = {90: '<!-- Peaks -->', 420: '[](https://example.com) `x`',
              53: '``\n# y'}
    bugs = [dict(BUG, number=n, title=t, html_url=f'{URL}{n}')
            for n, t in titles.items()]
    result = self.run_gate(json.dumps([bugs]))
    self.assertEqual(result.returncode, 1)
    report = self.summary.read_text(encoding='utf-8')
    self.assertIn(f'- #53 ``` `` # y ``` ({URL}53)', report)
    self.assertIn(f'- #90 ` <!-- Peaks --> ` ({URL}90)', report)
    self.assertIn(f'- #420 `` [](https://example.com) `x` `` ({URL}420)',
                  report)

  def test_summary_too_long(self):
    others = [dict(PEAKS, number=n, title='x' * 1000, html_url=f'{URL}{n}')
              for n in range(1, 1001)]
    result = self.run_gate(json.dumps([others]), '--record-approval')
    self.assertEqual(result.returncode, 1)
    self.assertIn('too long for the job summary', result.stderr)
    self.assertFalse(self.summary.exists())
    self.assertFalse(self.output.exists())

  def test_pages_beyond_the_first(self):
    others = [dict(PEAKS, number=n, html_url=f'{URL}{n}')
              for n in range(1000, 1101)]
    pages = [others[:100], others[100:]]
    result = self.run_gate(json.dumps(pages), '--record-approval')
    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    self.assertIn('Open bugs:\n\nNone.', result.stdout)
    self.assertIn(f'- #1100 ` Peaks ramp ` ({URL}1100)', result.stdout)
    self.output.unlink()
    result = self.run_gate(json.dumps([*pages, [BUG]]), '--record-approval')
    self.assertEqual(result.returncode, 1)
    self.assertIn(f"Open bugs:\n\n- #420 ` Oliverb sustain ` ({URL}420)",
                  result.stdout)
    self.assertFalse(self.output.exists())

  def test_reads_must_agree(self):
    # A page shift between reads skips an issue in one of them.
    pull = dict(BUG, number=7, title='Fix', html_url=f'{PULL}7',
                pull_request={})
    for again in ([[PEAKS]], [[BUG]], [[PEAKS, BUG, pull]],
                  [[dict(BUG, labels=[*PEAKS['labels']])]]):
      with self.subTest(again=again):
        result = self.run_gate(json.dumps([[PEAKS, BUG]]), '--record-approval',
                               again=json.dumps(again))
        self.assertEqual(result.returncode, 1)
        self.assertIn('changed while they were read', result.stderr)
        self.assertFalse(self.output.exists())

  def test_pull_requests_are_skipped(self):
    pull = dict(BUG, number=7, title='Fix', html_url=f'{PULL}7',
                pull_request={})
    result = self.run_gate(json.dumps([[PEAKS, pull, BUG]]))
    self.assertEqual(result.returncode, 1)
    self.assertIn(f"Open bugs:\n\n- #420 ` Oliverb sustain ` ({URL}420)\n\n",
                  result.stdout)
    self.assertNotIn('#7', result.stdout)
    result = self.run_gate(json.dumps([[PEAKS, pull]]))
    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

  def test_malformed_input(self):
    pull = dict(BUG, number=7, pull_request={}, labels=[{'name': 'bug'}])
    unlabelled = {k: v for k, v in BUG.items() if k != 'labels'}
    for data in ('', '[', '{}', '[]', '[{}]', '[[{}]]', '[[], {}]',
                 json.dumps([[dict(BUG, number=True)]]),
                 json.dumps([[unlabelled]]),
                 json.dumps([[dict(BUG, labels=['other-module'])]]),
                 json.dumps([[dict(PEAKS, labels=[{'name': 'other-module'}])]]),
                 json.dumps([[BUG, BUG]]),
                 json.dumps([[PEAKS], [PEAKS]]),
                 json.dumps([[dict(BUG, pull_request=None)]]),
                 json.dumps([[dict(BUG, pull_request=True)]]),
                 json.dumps([[dict(BUG, pull_request={})]]),
                 json.dumps([[{'pull_request': {}, 'html_url': f'{PULL}7'}]]),
                 '[[{"number": 90, "title": "Peaks ramp", "html_url": "u",'
                 ' "labels": [{"name": "bug"}],'
                 ' "labels": [{"name": "bug"}, {"name": "other-module"}]}]]'):
      with self.subTest(data=data):
        result = self.run_gate(data, '--record-approval')
        self.assertEqual(result.returncode, 1)
        self.assertIn('Release bug gate', result.stderr)
        self.assertFalse(self.output.exists())

  def test_approval_covers_the_reviewed_list(self):
    result = self.run_gate('[[]]', '--record-approval')
    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    key, digest = self.output.read_text(encoding='utf-8').strip().split('=')
    self.assertEqual(key, 'bug-list')
    self.env['APPROVED_BUG_LIST'] = digest
    result = self.run_gate('[[]]')
    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    self.env['APPROVED_BUG_LIST'] = 'different-digest'
    result = self.run_gate('[[]]')
    self.assertEqual(result.returncode, 1)
    self.assertIn('The open bug list changed', result.stdout)


if __name__ == '__main__':
  unittest.main()
