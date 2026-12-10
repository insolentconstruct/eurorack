#!/usr/bin/env bash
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
# Exercise publish.sh with a temporary fixture and a local gh stub.
set -euo pipefail
if [[ $# == 0 ]]; then
  exec python3 -c '
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory() as directory:
  status = subprocess.call(["bash", sys.argv[1], directory])
sys.exit(status)
' "$0"
fi
tmp=$1
tag=drizzlet-test
export GITHUB_REPOSITORY=insolentconstruct/eurorack
export CHANGELOG="$tmp/CHANGELOG.md" RELEASE_NOTES="$tmp/notes.md"
export PATH="$tmp:$PATH" RELEASE_CALL="$tmp/release-call"
unset APPROVED_BUG_LIST GITHUB_STEP_SUMMARY BUGS BUGS_AGAIN RELEASE_ENVIRONMENT ISSUE_QUERY_FAIL
mkdir "$tmp/assets"
printf 'Test release notes.\n' > "$RELEASE_NOTES"
for name in "$tag-wav.zip" "$tag-combo.zip" "$tag-combo.hex" NOTICE.txt \
    profile-features.json OPTIONS.md options-guide.svg options-guide-mobile.svg; do
  touch "$tmp/assets/$name"
done
(cd "$tmp/assets" && sha256sum ./* > sums && mv sums SHA256SUMS)
cat > "$tmp/gh" <<'STUB'
#!/usr/bin/env bash
case "$1 $2" in
  'api repos/insolentconstruct/eurorack/environments/release')
    [[ $# == 2 && ${RELEASE_ENVIRONMENT:-missing} != missing ]] || exit 1
    printf '%s\n' "$RELEASE_ENVIRONMENT"
    ;;
  'api --paginate')
    [[ ${ISSUE_QUERY_FAIL:-0} != 1 ]] || exit 1
    [[ $* == 'api --paginate --slurp repos/insolentconstruct/eurorack/issues?state=open&labels=bug&sort=updated&per_page=100' ]] || exit 3
    # publish.sh reads twice; BUGS_AGAIN is the second read.
    reads=$(cat "$RELEASE_CALL-reads" 2>/dev/null || echo 0)
    echo $(((reads + 1) % 2)) > "$RELEASE_CALL-reads"
    if [[ $reads == 1 ]]; then
      printf '%s\n' "${BUGS_AGAIN:-${BUGS:-[[]]}}"
    else
      printf '%s\n' "${BUGS:-[[]]}"
    fi
    ;;
  'release view') exit 1 ;;
  'release create') printf '%s\n' "$@" > "$RELEASE_CALL"; exit 42 ;;
  *) exit 99 ;;
esac
STUB
chmod +x "$tmp/gh"

check_label() {
  local label=$1 prerelease=$2 latest=$3 status=0
  printf "## test (tag \`%s\`, %s)\n\nTest changes.\n" "$tag" "$label" > "$CHANGELOG"
  bash beads/build/publish.sh "$tag" "$tmp/assets" > "$tmp/log" 2>&1 || status=$?
  if [[ $status != 42 ]] ||
      ! grep -qxF -- "--prerelease=$prerelease" "$RELEASE_CALL" ||
      ! grep -qxF -- "--latest=$latest" "$RELEASE_CALL"; then
    echo "ERROR: publish label '$label' should set prerelease=$prerelease and latest=$latest" >&2
    cat "$tmp/log" >&2
    exit 1
  fi
}

check_label 'release candidate 1 "Rime"' true false
check_label 'RC 2' true false
check_label 'alpha 2' true false
check_label 'preview' true false
check_label 'beta 4' false true

mv "$RELEASE_CALL" "$tmp/previous-call"
# The last labels key adds other-module; a lenient decoder would publish.
export BUGS='[[{"number":420,"title":"Oliverb sustain","html_url":"https://github.com/insolentconstruct/eurorack/issues/420",
  "labels":[{"name":"bug"}],"labels":[{"name":"bug"},{"name":"other-module"}]}]]'
status=0
bash beads/build/publish.sh "$tag" "$tmp/assets" > "$tmp/log" 2>&1 || status=$?
if [[ $status != 1 || -e $RELEASE_CALL ]]; then
  echo 'ERROR: publish must refuse duplicate keys in the bug list' >&2
  cat "$tmp/log" >&2
  exit 1
fi

export BUGS='[[{"number":90,"title":"Peaks ramp","html_url":"https://github.com/insolentconstruct/eurorack/issues/90",
  "labels":[{"name":"bug"},{"name":"other-module"}]},
  {"number":420,"title":"Oliverb sustain","html_url":"https://github.com/insolentconstruct/eurorack/issues/420",
  "labels":[{"name":"bug"}]}]]'
status=0
bash beads/build/publish.sh "$tag" "$tmp/assets" > "$tmp/log" 2>&1 || status=$?
if [[ $status != 1 || -e $RELEASE_CALL ]] ||
    ! grep -qF '#420 ` Oliverb sustain `' "$tmp/log"; then
  echo 'ERROR: publish must stop before release creation when a bug is open' >&2
  cat "$tmp/log" >&2
  exit 1
fi

# A bug-labelled pull request is skipped.
export BUGS='[[{"number":90,"title":"Peaks ramp","html_url":"https://github.com/insolentconstruct/eurorack/issues/90",
  "labels":[{"name":"bug"},{"name":"other-module"}]},
  {"number":7,"title":"Fix","html_url":"https://github.com/insolentconstruct/eurorack/pull/7","labels":[{"name":"bug"}],
  "pull_request":{}}]]'
status=0
bash beads/build/publish.sh "$tag" "$tmp/assets" > "$tmp/log" 2>&1 || status=$?
if [[ $status != 42 || ! -e $RELEASE_CALL ]] ||
    ! grep -qF '#90 ` Peaks ramp `' "$tmp/log"; then
  echo 'ERROR: an other-module bug must be listed without stopping release' >&2
  cat "$tmp/log" >&2
  exit 1
fi

# A pull request closed between the reads can hide a shifted bug.
export BUGS_AGAIN='[[{"number":90,"title":"Peaks ramp","html_url":"https://github.com/insolentconstruct/eurorack/issues/90",
  "labels":[{"name":"bug"},{"name":"other-module"}]}]]'
mv "$RELEASE_CALL" "$tmp/previous-call"
status=0
bash beads/build/publish.sh "$tag" "$tmp/assets" > "$tmp/log" 2>&1 || status=$?
if [[ $status != 1 || -e $RELEASE_CALL ]] ||
    ! grep -qF 'changed while they were read' "$tmp/log"; then
  echo 'ERROR: publish must compare two reads of the bug list' >&2
  cat "$tmp/log" >&2
  exit 1
fi

unset BUGS BUGS_AGAIN RELEASE_NOTES
export GITHUB_OUTPUT="$tmp/output" GITHUB_STEP_SUMMARY="$tmp/summary"
owner='{"type":"User","reviewer":{"login":"insolentconstruct"}}'
other='{"type":"User","reviewer":{"login":"other-user"}}'
release_environment() {
  printf '{"can_admins_bypass":%s,"protection_rules":[{"type":"required_reviewers","reviewers":[%s]}]}\n' "$1" "$2"
}

RELEASE_ENVIRONMENT=$(release_environment false "$owner") \
  bash beads/build/publish.sh "$tag" --check-bugs > "$tmp/log"
grep -qF 'bug-list=' "$GITHUB_OUTPUT"
grep -qxF 'None.' "$GITHUB_STEP_SUMMARY"

check_rejected_environment() {
  local scenario=$1 environment=$2 status=0
  : > "$GITHUB_STEP_SUMMARY"
  RELEASE_ENVIRONMENT=$environment \
    bash beads/build/publish.sh "$tag" --check-bugs > "$tmp/log" 2>&1 || status=$?
  if [[ $status != 1 ]] ||
      ! grep -qF 'Configure the release environment: insolentconstruct as the only required reviewer, admin bypass off' "$GITHUB_STEP_SUMMARY"; then
    echo "ERROR: --check-bugs must fail with $scenario" >&2
    cat "$tmp/log" >&2
    exit 1
  fi
}

check_rejected_environment 'a different reviewer' "$(release_environment false "$other")"
check_rejected_environment 'two reviewers' "$(release_environment false "$owner,$other")"
check_rejected_environment 'admin bypass enabled' "$(release_environment true "$owner")"
check_rejected_environment 'no release environment' missing

: > "$GITHUB_STEP_SUMMARY"
status=0
ISSUE_QUERY_FAIL=1 RELEASE_ENVIRONMENT=$(release_environment false "$owner") \
  bash beads/build/publish.sh "$tag" --check-bugs > "$tmp/log" 2>&1 || status=$?
if [[ $status != 1 ]] ||
    ! grep -qxF 'Release bug gate: cannot fetch open bugs.' "$GITHUB_STEP_SUMMARY"; then
  echo 'ERROR: --check-bugs must fail and summarize the issue query failure' >&2
  cat "$tmp/log" >&2
  exit 1
fi
echo 'Publish label, bug gate and release environment checks passed.'
