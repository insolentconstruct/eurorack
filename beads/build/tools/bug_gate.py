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
"""Check the published Known issues section against the open bug list."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import sys


HEADING = '## Known issues'
SETEXT = re.compile(r'[ \t]*(?:={3,}|-{3,})[ \t]*')
HIDDEN = re.compile(
    r'^ {0,3}(?P<fence>(?P<marker>[`~])(?P=marker){2,})[^\n]*\n'
    r'.*?(?:^ {0,3}(?P=fence)(?P=marker)*[ \t]*$|\Z)'
    r'|<!--.*?(?:-->|\Z)'
    r'|(?<!`)(?P<ticks>`+)(?!`).*?(?<!`)(?P=ticks)(?!`)',
    re.DOTALL | re.MULTILINE)


def known_issues(notes, repo):
  lines = notes.split('\n')
  # Mask whole spans before scanning lines, including code that crosses lines.
  visible = HIDDEN.sub(
      lambda match: re.sub(r'[^\n]', '\x00', match[0]), notes).split('\n')
  section = []
  matches = {}
  issue_link = re.compile(
      rf'(?<![!\\])\[[^\[\]\n]*\]'
      rf'\(https://github\.com/{re.escape(repo)}/issues/([1-9][0-9]*)'
      r'(?:#[^\s()<>\x00]*)?\)')
  for start, line in enumerate(visible):
    if line == HEADING:
      section.append(lines[start])
      for raw, rendered in zip(lines[start + 1:], visible[start + 1:]):
        if raw.lstrip(' ').startswith('#'):
          break
        section.append(raw)
        if re.match(r'- \S', rendered):
          for match in issue_link.finditer(rendered):
            matches.setdefault(int(match[1]), raw)
      break
  # Fail closed on HTML and Setext headings, which can hide or move sections.
  invalid = (any(SETEXT.fullmatch(line) for line in lines) or
             re.search(r'<(?:pre|script|style|textarea)\b|<!\[CDATA\[|<\?', notes,
                       re.I) is not None or
             any('![' in line for line in section) or
             any(re.search(r'<[A-Za-z/!]', line) for line in section) or
             (bool(section) and lines.index(section[0]) > 0 and
              lines[lines.index(section[0]) - 1].strip() != '') or
             any(re.match(r' {0,3}\[[^\]]+\]:', line) for line in lines) or
             any(re.match(r'^(?: {0,3}\t| {4})', line) for line in section))
  return section, matches, invalid


def main():
  parser = argparse.ArgumentParser(description=__doc__)
  parser.add_argument('tag')
  parser.add_argument('notes', type=Path, help='the release notes to publish')
  parser.add_argument('--record-approval', action='store_true')
  args = parser.parse_args()

  try:
    repo = os.environ['GITHUB_REPOSITORY']
    bugs = json.load(sys.stdin)
    if (not isinstance(bugs, list) or
        any(not isinstance(bug, dict) or type(bug.get('number')) is not int or
            bug['number'] < 1 or not isinstance(bug.get('title'), str) or
            not isinstance(bug.get('url'), str) for bug in bugs)):
      raise ValueError('expected a JSON list of issues with number, title and url')
    if len(bugs) >= 500:
      raise ValueError('the query reached its 500-issue limit')
    bugs.sort(key=lambda bug: bug['number'])
    section, matches, invalid = known_issues(
        args.notes.read_text(encoding='utf-8'), repo)
    missing = [bug for bug in bugs if bug['number'] not in matches]
    errors = []
    if invalid:
      errors.append('Use plain `- ` list items in Known issues, ATX headings, '
                    'inline links and no HTML in the release notes.')
    if missing:
      where = ('is missing links in Known issues' if section else
               'is missing a Known issues section')
      errors.append(f'The release notes {where}. Missing open bugs:')
      errors.extend(f"- #{bug['number']} {bug['title']} ({bug['url']})"
                    for bug in missing)

    digest = hashlib.sha256(json.dumps(bugs, sort_keys=True).encode()).hexdigest()
    approved = os.environ.get('APPROVED_BUG_LIST')
    if approved is not None and approved != digest:
      errors.append('The open bug list changed after the gate ran. Rerun the '
                    'workflow and review the new summary before approving.')

    summary = []
    if errors:
      summary.extend([f'Release bug gate failed for {args.tag}.', '', *errors, ''])
    summary.extend(['Open bugs:' if errors else
                    'Open bugs shipped as known issues:', ''])
    for bug in bugs:
      number = bug['number']
      line = matches.get(number, 'Missing Known issues link.')
      summary.append(f"- #{number} {bug['title']} — {line}")
    if not bugs:
      summary.append('None.')
    for number in sorted(matches.keys() - {bug['number'] for bug in bugs}):
      summary.extend(['', f'Warning: #{number} is absent from the open bug list '
                      '(it may be closed or lack the bug label).'])
    summary.append('')
    summary.extend(section)
    if not section:
      summary.append('The release notes have no Known issues section.')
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
