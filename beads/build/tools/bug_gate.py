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
"""Require no open Drizzlet bugs before release."""

import argparse
import hashlib
import json
import os
import re
import sys


# Bugs in another module's firmware, such as Peaks, don't gate Drizzlet.
OTHER_MODULE = 'other-module'


def unique(pairs):
  keys = [key for key, _ in pairs]
  if len(set(keys)) != len(keys):
    raise ValueError('duplicate JSON keys')
  return dict(pairs)


def parse(pages):
  """Return the open bugs, without pull requests, and every row's number."""
  if (not isinstance(pages, list) or not pages or
      any(not isinstance(page, list) or
          any(not isinstance(issue, dict) for issue in page)
          for page in pages)):
    raise ValueError('expected the issues API pages as JSON lists')
  rows = [issue.get('number') for page in pages for issue in page]
  if any(type(number) is not int or number < 1 for number in rows):
    raise ValueError('expected issues and pull requests with a number')
  bugs = []
  for issue in (issue for page in pages for issue in page):
    if 'pull_request' in issue:
      if (not isinstance(issue['pull_request'], dict) or
          '/pull/' not in str(issue.get('html_url'))):
        raise ValueError('expected a pull request with a pull URL')
      continue
    labels = issue.get('labels')
    if (not isinstance(issue.get('title'), str) or
        not isinstance(issue.get('html_url'), str) or
        not isinstance(labels, list) or
        any(not isinstance(label, dict) or
            not isinstance(label.get('name'), str) for label in labels) or
        all(label['name'] != 'bug' for label in labels)):
      raise ValueError('expected issues with number, title, html_url and the '
                       'bug label')
    bugs.append({'number': issue['number'], 'title': issue['title'],
                 'url': issue['html_url'],
                 'other': any(label['name'] == OTHER_MODULE
                              for label in labels)})
  if len({bug['number'] for bug in bugs}) != len(bugs):
    raise ValueError('an issue appears twice')
  return sorted(bugs, key=lambda bug: bug['number']), sorted(rows)


def read_bugs(stream):
  """Return the open bugs from two reads of the issues API pages."""
  reads = json.load(stream, object_pairs_hook=unique)
  if not isinstance(reads, list) or len(reads) != 2:
    raise ValueError('expected two reads of the issues API pages')
  # Recently updated first, a row is skipped only after a read row is removed
  # or an unread row is updated, which leaves one read with a missing or
  # repeated row; compare all rows, pull requests too.
  (bugs, rows), again = (parse(pages) for pages in reads)
  if (bugs, rows) != again:
    raise ValueError('the open bugs changed while they were read; rerun')
  return bugs


# GitHub drops a larger job summary but keeps the step green.
SUMMARY_LIMIT = 1000000


def line(bug):
  # Inline code, so a title can't hide text from the approver as Markdown.
  title = ' '.join(bug['title'].split())
  fence = '`' * (max(map(len, re.findall('`+', title)), default=0) + 1)
  return f"- #{bug['number']} {fence} {title} {fence} ({bug['url']})"


def main():
  parser = argparse.ArgumentParser(description=__doc__)
  parser.add_argument('tag')
  parser.add_argument('--record-approval', action='store_true')
  args = parser.parse_args()

  try:
    bugs = read_bugs(sys.stdin)
    other = [bug for bug in bugs if bug['other']]
    blocking = [bug for bug in bugs if not bug['other']]
    errors = []
    if blocking:
      errors.append('A release requires zero open Drizzlet bugs.')

    digest = hashlib.sha256(json.dumps(bugs, sort_keys=True).encode()).hexdigest()
    approved = os.environ.get('APPROVED_BUG_LIST')
    if approved is not None and approved != digest:
      errors.append('The open bug list changed after the gate ran. Rerun the '
                    'workflow and review the new summary before approving.')

    summary = []
    if errors:
      summary.extend([f'Release bug gate failed for {args.tag}.', '', *errors, ''])
    summary.extend(['Open bugs:', ''])
    summary.extend(line(bug) for bug in blocking)
    if not blocking:
      summary.append('None.')
    if other:
      summary.extend(
          ['', f'Open bugs labelled {OTHER_MODULE}, not gating:', ''])
      summary.extend(line(bug) for bug in other)
    report = '\n'.join(summary).rstrip() + '\n'
    if len(report.encode()) > SUMMARY_LIMIT:
      raise ValueError('the bug list is too long for the job summary')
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
