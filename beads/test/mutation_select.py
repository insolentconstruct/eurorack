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
"""Picks the mutation cases a pull request must run, or asks for all shards.

All shards run for a change to shared code or to the test harness. Otherwise
the cases run that are new or changed, that mutate a changed file, or whose
test program's file changed."""

import ast
import re
import subprocess

# A change here can stop any test from catching its fault.
SHARED = re.compile(
    r'(stmlib|\.gitmodules|\.github/workflows/beads-mutation\.yml|'
    r'(clouds|plaits|rings)/.*|beads/.*\.h|beads/dsp/processor[^/]*\.cc|'
    r'beads/(.*/)?(makefile|[^/]*\.mk)|beads/resources[^/]*|'
    r'beads/test/(?!.*(_test\.cc|\.md)$|mutation_check\.py$).*)$')
HARNESS = 'beads/test/mutation_check.py'


def split_harness(source):
  """Returns the case list's entries and everything else in the harness."""
  tree = ast.parse(source)
  table = next(node.value for node in tree.body
      if isinstance(node, ast.Assign) and
      getattr(node.targets[0], 'id', None) == 'cases')
  entries = [ast.dump(entry) for entry in table.elts]
  table.elts = []
  return entries, ast.dump(tree)


def select(root, base, cases):
  """Returns (None, 1-based case numbers) or (reason to run all shards, [])."""
  def git(*arguments):
    return subprocess.run(('git',) + arguments, cwd=root, check=True,
        capture_output=True, text=True).stdout

  def before(path):
    return git('show', base + ':' + path) if git(
        'ls-tree', base, '--', path) else ''

  def after(path):
    return (root / path).read_text() if (root / path).exists() else ''

  changed = git('diff', '--name-only', '--no-renames', base).splitlines()
  for path in changed:
    if SHARED.match(path):
      return 'shared code or test harness: ' + path, []

  selected = set()
  if HARNESS in changed:
    old, old_rest = split_harness(before(HARNESS))
    new, new_rest = split_harness(after(HARNESS))
    if old_rest != new_rest:
      return 'mutation_check.py changed outside its case list', []
    selected.update(i for i, entry in enumerate(new, 1) if entry not in old)

  # A suite's test file may include other test files.
  def sources(path):
    yield path
    for name in re.findall(r'^#include "(beads/test/\w+_test\.cc)"',
        after(path), re.MULTILINE):
      yield from sources(name)

  # Any edit of a test file, main() included, can stop its cases failing.
  for i, case in enumerate(cases, 1):
    test = 'beads/test/%s_test.cc' % case[1]
    if not (root / case[2]).is_file() or not (root / test).is_file():
      return 'case %d names a missing file' % i, []
    if case[2] in changed or not set(changed).isdisjoint(sources(test)):
      selected.add(i)

  # A shard's worth of cases would not finish within this one job.
  if len(selected) > len(cases) // 12:
    return '%d cases are affected' % len(selected), []
  return None, sorted(selected)
