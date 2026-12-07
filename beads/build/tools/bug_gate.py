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
"""Require an empty open bug list before release."""

import argparse
import hashlib
import json
import os
import sys


def main():
  parser = argparse.ArgumentParser(description=__doc__)
  parser.add_argument('tag')
  parser.add_argument('--record-approval', action='store_true')
  args = parser.parse_args()

  try:
    bugs = json.load(sys.stdin)
    if (not isinstance(bugs, list) or
        any(not isinstance(bug, dict) or type(bug.get('number')) is not int or
            bug['number'] < 1 or not isinstance(bug.get('title'), str) or
            not isinstance(bug.get('url'), str) for bug in bugs)):
      raise ValueError('expected a JSON list of issues with number, title and url')
    bugs.sort(key=lambda bug: bug['number'])
    errors = []
    if bugs:
      errors.append('A release requires zero open bugs.')
    if len(bugs) >= 500:
      errors.append('The query reached its 500-issue limit.')

    digest = hashlib.sha256(json.dumps(bugs, sort_keys=True).encode()).hexdigest()
    approved = os.environ.get('APPROVED_BUG_LIST')
    if approved is not None and approved != digest:
      errors.append('The open bug list changed after the gate ran. Rerun the '
                    'workflow and review the new summary before approving.')

    summary = []
    if errors:
      summary.extend([f'Release bug gate failed for {args.tag}.', '', *errors, ''])
    summary.extend(['Open bugs:', ''])
    summary.extend(f"- #{bug['number']} {bug['title']} ({bug['url']})"
                   for bug in bugs)
    if not bugs:
      summary.append('None.')
    report = '\n'.join(summary).rstrip() + '\n'
    print(report, end='')
    if summary_path := os.environ.get('GITHUB_STEP_SUMMARY'):
      with open(summary_path, 'a', encoding='utf-8') as output:
        output.write(report)

    if errors:
      return 1
    if args.record_approval:
      with open(os.environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as output:
        output.write(f'bug-list={digest}\n')
  except (OSError, ValueError, KeyError) as error:
    print(f'Release bug gate for {args.tag}: {error}', file=sys.stderr)
    return 1
  return 0


if __name__ == '__main__':
  sys.exit(main())
