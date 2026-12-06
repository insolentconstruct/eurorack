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
    self.env = dict(os.environ, GITHUB_REPOSITORY=REPO,
                    GITHUB_STEP_SUMMARY=str(self.summary),
                    GITHUB_OUTPUT=str(self.output))
    self.env.pop('APPROVED_BUG_LIST', None)

  def run_gate(self, notes, bugs, *options):
    path = self.root / 'notes.md'
    path.write_text(notes, encoding='utf-8')
    return subprocess.run(
        [sys.executable, str(GATE), 'drizzlet-test', str(path), *options],
        input=json.dumps(bugs), env=self.env, capture_output=True, text=True)

  def test_links_and_summary(self):
    for link in (f'[report]({URL}420)', f'[report]({URL}420#issuecomment-7)'):
      with self.subTest(link=link):
        self.summary.unlink(missing_ok=True)
        line = f'- Long tail ({link}).'
        notes = f'## Known issues\n\n{line}\n\n- A separate limitation.\n\n## Credits\n'
        result = self.run_gate(notes, [BUG])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        report = self.summary.read_text(encoding='utf-8')
        self.assertEqual(report, result.stdout)
        self.assertIn('Open bugs shipped as known issues:', report)
        self.assertIn(f'#420 Oliverb sustain — {line}', report)
        self.assertIn('## Known issues\n\n' + line, report)
        self.assertIn('A separate limitation.', report)
        self.assertNotIn('Credits', report)

  def test_missing_open_bug(self):
    link = f'[report]({URL}420)'
    cases = {
        'Setext heading': f'- {link}\n\nChanges\n-------',
        'Setext heading elsewhere': f'Changes\n===\n\n## Known issues\n- {link}',
        'empty ATX heading': f'##\n- {link}',
        'four-space indent': '    - #420',
        'tab indent': f'\t- {link}',
        'multiline code': f'- `start\n- #420 {link}\nend`',
        'inline code': f'- `{link}`',
        'fenced code': f'```md\n- #420 {link}\n```',
        'HTML comment': f'<!--\n- #420 {link}\n-->',
        'reference link': f'- [#420][ref]\n\n[ref]: {URL}420',
        'fragment link': '- [x](#420)',
        'bare issue number': '- Long tail (#420).',
        'bare URL': f'- {URL}420',
        'another repository': '- [report](https://github.com/other/repo/issues/420)',
        'another section': f'## Changes\n- {link}',
        'indented heading ends section': f'  ## Changes\n- {link}',
        'five spaces after dash': f'-     {link}',
        'indented list item': f' - {link}',
        'image': f'- !{link}',
        'escaped link': f'- \\{link}',
        'query string': f'- [report]({URL}420?extra)',
        'other issue': f'- [report]({URL}4200)',
    }
    format_errors = {'Setext heading', 'Setext heading elsewhere',
                     'four-space indent', 'tab indent'}
    for name, body in cases.items():
      with self.subTest(name=name):
        self.summary.unlink(missing_ok=True)
        notes = body if name == 'Setext heading elsewhere' else f'## Known issues\n{body}'
        result = self.run_gate(notes, [BUG])
        self.assertEqual(result.returncode, 1)
        report = self.summary.read_text(encoding='utf-8')
        self.assertIn('#420 Oliverb sustain', report)
        self.assertIn('## Known issues', report)
        if name in format_errors:
          self.assertIn('Use plain `- ` list items', report)
        if not name.startswith('Setext heading'):
          self.assertIn('Missing open bugs', report)

  def test_invalid_markdown(self):
    link = f'[report]({URL}420)'
    section = f'## Known issues\n\n- {link}\n'
    cases = {
        'HTML attribute in section': f"## Known issues\n\n- <span title='{link}'>Report</span>",
        'reference definition before section': f'[ref]: {URL}420\n\n{section}',
        'reference definition in section': f'{section}\n[ref]: {URL}420',
        'reference definition after section': f'{section}\n## Changes\n\n[ref]: {URL}420',
        'HTML immediately before heading': f'<div>\n{section}',
        'pre before section': f'<pre>Example</pre>\n\n{section}',
        'pre after section': f'{section}\n## Changes\n\n<pre>Example</pre>',
        'image around link': f'## Known issues\n\n- ![see {link}](image.png)\n',
        'CDATA before section': f'<![CDATA[\n\n{section}\n## Changes\n]]>\n',
        'processing instruction': f'<?x\n\n{section}\n?>\n',
    }
    for name, notes in cases.items():
      with self.subTest(name=name):
        result = self.run_gate(notes, [BUG])
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn('Use plain `- ` list items', result.stdout)

  def test_rc1_notes(self):
    notes = (GATE.parent.parent / 'release-notes' / '2026.12.03.md').read_text(
        encoding='utf-8')
    result = self.run_gate(notes, [BUG])
    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

  def test_no_section_with_open_bug(self):
    result = self.run_gate('## Changes\nFixed #420.', [BUG])
    self.assertEqual(result.returncode, 1)
    self.assertIn('missing a Known issues section', result.stdout + result.stderr)

  def test_no_open_bugs(self):
    result = self.run_gate('## Changes\nSome changes.', [])
    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    self.assertIn('None.', result.stdout)

  def test_warning_for_issue_absent_from_open_list(self):
    result = self.run_gate(f'## Known issues\n- [report]({URL}420) and [report]({URL}53)\n', [BUG])
    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    self.assertIn('Warning: #53', result.stdout)

  def test_all_open_bugs_listed(self):
    another = {'number': 53, 'title': 'Rate change', 'url': f'{URL}53'}
    result = self.run_gate(f'## Known issues\n- [report]({URL}420)\n- [report]({URL}53)\n',
                           [BUG, another])
    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    self.assertIn('#420 Oliverb sustain', result.stdout)
    self.assertIn('#53 Rate change', result.stdout)

  def test_approval_covers_the_reviewed_list(self):
    notes = f'## Known issues\n- [report]({URL}420) and [report]({URL}53)\n'
    result = self.run_gate(notes, [BUG], '--record-approval')
    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    self.env['APPROVED_BUG_LIST'] = self.output.read_text().strip().split('=')[1]
    result = self.run_gate(notes, [BUG])
    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    another = {'number': 53, 'title': 'Rate change', 'url': f'{URL}53'}
    result = self.run_gate(notes, [another, BUG])
    self.assertEqual(result.returncode, 1)
    self.assertIn('The open bug list changed', result.stdout + result.stderr)


if __name__ == '__main__':
  unittest.main()
