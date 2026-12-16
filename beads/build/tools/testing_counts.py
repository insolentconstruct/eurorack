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
"""Check or update the host test source inventory in TESTING.md."""

import argparse
from pathlib import Path
import re
import subprocess
import sys


BEADS = Path(__file__).resolve().parents[2]
NUMBER = r'([0-9][0-9,]*)'
SUMMARY = re.compile(
    rf'^## Totals and release builds\r?\n\r?\nThe {NUMBER} host programs in the table below hold '
    rf'{NUMBER} named test sections and\r?\n{NUMBER} assertion sites; '
    rf'the mutation check has {NUMBER} deliberate fault patterns\.', re.MULTILINE)
TABLE = re.compile(
    r'^\| Program \| Tests \| Assertion sites \|\r?\n'
    r'\|---\|---:\|---:\|\r?\n((?:\|[^\n]*\n)+)', re.MULTILINE)
ROW = re.compile(rf'\| (\w+) \| {NUMBER} \| {NUMBER} \|\r?\n')
TOTAL = re.compile(
    rf'\| \*\*Total\*\* \| \*\*{NUMBER}\*\* \| \*\*{NUMBER}\*\* \|\r?\n')
CPP_LITERAL_OR_COMMENT = re.compile(
    r'//[^\n]*|/\*[\s\S]*?\*/|'
    r'R"([^ ()\\\t\r\n]{0,16})\([\s\S]*?\)\1"|'
    r'"(?:\\[\s\S]|[^"\\])*"|\x27(?:\\[\s\S]|[^\x27\\])*\x27')


def source_counts(source):
  # Keep string arguments visible and hide their contents.
  source = source.replace('\\\n', '')
  code = CPP_LITERAL_OR_COMMENT.sub(
      lambda match: '""' if match[0].startswith(('"', 'R"')) else ' ',
      source)
  code = re.sub(r'^\s*#\s*define\s+CHECK\b[^\n]*', '', code,
                flags=re.MULTILINE)
  return (len(re.findall(r'\btest_checker\s*\.\s*Start\s*\(\s*(?:u8|[uUL])?""',
                         code)),
          len(re.findall(r'\bCHECK\s*\(', code)))


def mutation_count(test_dir):
  # Use the runner's case list and shard coverage check.
  result = subprocess.check_output(
      [sys.executable, str(test_dir / 'mutation_check.py'), '--patterns-only'],
      text=True)
  match = re.fullmatch(r'All (\d+) mutation patterns occur exactly once\n',
                       result)
  if match is None:
    raise ValueError('unexpected mutation_check.py --patterns-only output')
  return int(match[1])


def update_inventory(document, test_dir):
  summaries = list(SUMMARY.finditer(document))
  table = TABLE.search(document)
  if len(summaries) != 1 or table is None:
    raise ValueError('expected one summary and the program inventory table')
  summary = summaries[0]

  changes = []
  mismatches = []

  def compare(match, group, count, label):
    old = match[group]
    new = f'{count:,}'
    if old != new:
      changes.append((*match.span(group), new))
      mismatches.append(f'{label}: documented {old}, counted {new}')

  programs = set()
  sections = sites = 0
  cursor = table.start(1)
  while row := ROW.match(document, cursor):
    program = row[1]
    if program in programs:
      raise ValueError(f'duplicate program row: {program}')
    programs.add(program)
    source = (test_dir / f'{program}_test.cc').read_text(encoding='utf-8')
    tests, assertions = source_counts(source)
    compare(row, 2, tests, f'{program} named sections')
    compare(row, 3, assertions, f'{program} CHECK sites')
    sections += tests
    sites += assertions
    cursor = row.end()

  total = TOTAL.match(document, cursor)
  if not programs or total is None or total.end() != table.end(1):
    raise ValueError('expected program rows followed by the Total row')
  compare(total, 1, sections, 'Total named sections')
  compare(total, 2, sites, 'Total CHECK sites')
  compare(summary, 1, len(programs), 'Summary host programs')
  compare(summary, 2, sections, 'Summary named sections')
  compare(summary, 3, sites, 'Summary CHECK sites')
  compare(summary, 4, mutation_count(test_dir), 'Summary mutation patterns')

  for start, end, value in sorted(changes, reverse=True):
    document = document[:start] + value + document[end:]
  return document, mismatches


def main():
  parser = argparse.ArgumentParser(description=__doc__)
  mode = parser.add_mutually_exclusive_group(required=True)
  mode.add_argument('--check', action='store_true')
  mode.add_argument('--write', action='store_true')
  args = parser.parse_args()

  path = BEADS / 'build/docs/TESTING.md'
  try:
    with path.open(encoding='utf-8', newline='') as stream:
      document = stream.read()
    updated, mismatches = update_inventory(document, BEADS / 'test')
    if args.write and mismatches:
      with path.open('w', encoding='utf-8', newline='') as stream:
        stream.write(updated)
  except (OSError, ValueError, subprocess.CalledProcessError) as error:
    print(f'TESTING.md: {error}', file=sys.stderr)
    return 1

  if args.check and mismatches:
    for mismatch in mismatches:
      print(f'TESTING.md: {mismatch}', file=sys.stderr)
    return 1
  return 0


if __name__ == '__main__':
  sys.exit(main())
