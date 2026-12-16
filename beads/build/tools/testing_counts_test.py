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
"""Test inventory checks and updates through the command line."""

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


TOOL = Path(__file__).with_name('testing_counts.py')
DOCUMENT = """# Testing

## Totals and release builds

The 0 host programs in the table below hold 0 named test sections and
0 assertion sites; the mutation check has 0 deliberate fault patterns.
On the RC1 firmware commit (0 programs, 0 sections, 0 sites, 0 patterns).
The checked-in manifests pin application `9c09f1ff…`.

| Program | Tests | Assertion sites |
|---|---:|---:|
| spectral | 0 | 0 |
| **Total** | **0** | **0** |
"""


class TestingCountsTest(unittest.TestCase):
  def test_check_and_write(self):
    with tempfile.TemporaryDirectory() as temp:
      root = Path(temp)
      tool = root / 'build/tools' / TOOL.name
      tool.parent.mkdir(parents=True)
      shutil.copyfile(TOOL, tool)
      doc = root / 'build/docs/TESTING.md'
      doc.parent.mkdir()
      doc.write_text(DOCUMENT, encoding='utf-8')
      test_dir = root / 'test'
      test_dir.mkdir()
      (test_dir / 'spectral_test.cc').write_text('''
#define CHECK(x) Check(x)
test_checker /* section */ . Start(
    "Spectrum");
for (;;) { CHECK (a); CHECK(b); }
// CHECK(comment);
/* test_checker.Start("Comment"); */
const char* label = R"doc(CHECK(text) test_checker.Start("Text"))doc";
''', encoding='utf-8')
      (test_dir / 'spectral_fft_test.cc').write_text('CHECK(alternate);',
                                                     encoding='utf-8')
      (test_dir / 'mutation_check.py').write_text(
          'import sys\n'
          'assert sys.argv[1:] == ["--patterns-only"]\n'
          'print("All 1000 mutation patterns occur exactly once")\n',
          encoding='utf-8')

      def run(option):
        return subprocess.run([sys.executable, str(tool), option],
                              capture_output=True, text=True)

      result = run('--check')
      self.assertEqual(result.returncode, 1)
      self.assertEqual(result.stderr.splitlines(), [
          'TESTING.md: spectral named sections: documented 0, counted 1',
          'TESTING.md: spectral CHECK sites: documented 0, counted 2',
          'TESTING.md: Total named sections: documented 0, counted 1',
          'TESTING.md: Total CHECK sites: documented 0, counted 2',
          'TESTING.md: Summary host programs: documented 0, counted 1',
          'TESTING.md: Summary named sections: documented 0, counted 1',
          'TESTING.md: Summary CHECK sites: documented 0, counted 2',
          'TESTING.md: Summary mutation patterns: documented 0, counted 1,000',
      ])
      self.assertEqual(doc.read_text(encoding='utf-8'), DOCUMENT)

      result = run('--write')
      self.assertEqual(result.returncode, 0, result.stderr)
      expected = (DOCUMENT.replace('The 0 host', 'The 1 host')
                  .replace('hold 0 named', 'hold 1 named')
                  .replace('\n0 assertion', '\n2 assertion')
                  .replace('has 0 deliberate', 'has 1,000 deliberate')
                  .replace('| spectral | 0 | 0 |', '| spectral | 1 | 2 |')
                  .replace('**0** | **0**', '**1** | **2**'))
      self.assertEqual(doc.read_text(encoding='utf-8'), expected)
      result = run('--check')
      self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == '__main__':
  unittest.main()
