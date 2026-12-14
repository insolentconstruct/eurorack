#!/usr/bin/env bash
# Copyright 2026 Insolent Construct.
# Author: Insolent Construct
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

# Publish the GitHub release for a drizzlet-* tag from a build's artifacts.
# Usage: publish.sh TAG ARTIFACT_DIR   (needs GH_TOKEN and GITHUB_REPOSITORY)
# Run publish.sh TAG --check-bugs to record the bug list for release approval.
set -euo pipefail
tag=${1:?usage: publish.sh TAG ARTIFACT_DIR}
dir=${2:?usage: publish.sh TAG ARTIFACT_DIR}
repo=${GITHUB_REPOSITORY:?GITHUB_REPOSITORY is not set}
[[ $tag =~ ^drizzlet-[A-Za-z0-9._-]+$ ]] || { echo "Bad tag: $tag" >&2; exit 2; }

title="Drizzlet ${tag#drizzlet-}"
prerelease=false
notes="Alternative firmware for Mutable Instruments Beads, built on the vanilla Mutable Instruments source; not a Mutable Instruments product. Read the [README](https://github.com/$repo/blob/$tag/beads/build/README.md) first. How it was tested: [TESTING.md](https://github.com/$repo/blob/$tag/beads/build/docs/TESTING.md)."
# This release's CHANGELOG.md section, under its "## VERSION" heading.
changelog=${CHANGELOG:-beads/build/CHANGELOG.md}
changes=$(awk -v v="${tag#drizzlet-}" '
  /^## / {p = $2 == v; next}
  p
' "$changelog")
[[ -n ${changes//[[:space:]]/} ]] || { echo "No CHANGELOG.md section for ${tag#drizzlet-}" >&2; exit 1; }
# A release can replace the Changes section with its own page,
# beads/build/release-notes/VERSION.md; {TAG} there becomes the tag.
page=${RELEASE_NOTES:-beads/build/release-notes/${tag#drizzlet-}.md}
[[ -z ${RELEASE_NOTES:-} || -f $page ]] || { echo "No release notes page: $page" >&2; exit 1; }
if [[ -f $page ]]; then
  notes+=$'\n\n'"$(sed "s/{TAG}/$tag/g" "$page")"
else
  notes+=$'\n\n## Changes\n'"$changes"
fi
# Refuse release text with unfilled placeholders.
if grep -qF -e '[PENDING' -e '{TAG}' <<<"$changes"$'\n'"$notes"; then
  echo "Unfilled [PENDING or {TAG} in the CHANGELOG section or release notes" >&2
  exit 1
fi

check_bugs() {
  local query="repos/$repo/issues?state=open&labels=bug&sort=updated&per_page=100" bugs again
  # gh issue list --label searches an index that can lag; the issues API does not.
  # Pages can shift and skip a row; the gate compares two reads.
  if ! bugs=$(gh api --paginate --slurp "$query") ||
      ! again=$(gh api --paginate --slurp "$query"); then
    echo "Cannot fetch open bugs for $repo" >&2
    [[ -z ${GITHUB_STEP_SUMMARY:-} ]] || echo "Release bug gate: cannot fetch open bugs." >> "$GITHUB_STEP_SUMMARY"
    return 1
  fi
  python3 beads/build/tools/bug_gate.py "$tag" "$@" <<<"[$bugs,$again]"
}

if [[ $dir == --check-bugs ]]; then
  check_bugs --record-approval
  # Only the repository owner may approve, and admins may not bypass.
  if ! protected=$(gh api "repos/$repo/environments/release" | python3 -c '
import json, sys
e = json.load(sys.stdin)
ok = e.get("can_admins_bypass") is False and any(
    r.get("type") == "required_reviewers" and
    [v.get("reviewer", {}).get("login") for v in r.get("reviewers") or []] == [sys.argv[1]]
    for r in e.get("protection_rules") or [])
print("true" if ok else "false")' "${repo%%/*}") || [[ $protected != true ]]; then
    message="Configure the release environment: ${repo%%/*} as the only required reviewer, admin bypass off"
    echo "$message" >&2
    if [[ -n ${GITHUB_STEP_SUMMARY:-} ]]; then
      printf '\n%s\n' "$message" >> "$GITHUB_STEP_SUMMARY"
    fi
    exit 1
  fi
  exit 0
fi

# The heading's label, e.g. "alpha 2" from "## 2026.10.16 (tag `...`, alpha 2)", goes in the title.
heading=$(awk -v v="${tag#drizzlet-}" '/^## / && $2 == v {print; exit}' "$changelog")
if [[ $heading =~ ,\ ([^,()]+)\)$ ]]; then
  label=${BASH_REMATCH[1]}
  title+=" ($label)"
  # Alphas, release candidates and previews are pre-releases; betas are
  # public calls for testers and become the latest release.
  if [[ ${label,,} =~ (^|[^a-z])(alpha|rc|release[[:space:]]+candidate|preview)([^a-z]|$) ]]; then prerelease=true; fi
fi
latest=true
[[ $prerelease == false ]] || latest=false
assets=("$dir/$tag-wav.zip" "$dir/$tag-combo.zip" "$dir/$tag-combo.hex"
  "$dir/NOTICE.txt" "$dir/profile-features.json" "$dir/OPTIONS.md"
  "$dir/options-guide.svg" "$dir/options-guide-mobile.svg"
  "$dir/SHA256SUMS")

names() { for f in "$@"; do basename "$f"; done | sort; }

publish() {
  if gh release view "$tag" --repo "$repo" >/dev/null 2>&1; then
    # Re-run: make the existing release match this build.
    # Only a pre-release gives up Latest here; a re-run never moves Latest back.
    local keep=()
    [[ $latest == true ]] || keep=(--latest=false)
    gh release edit "$tag" --repo "$repo" --draft=false --prerelease=$prerelease \
      "${keep[@]}" --title "$title" --notes "$notes"
    gh release upload "$tag" --repo "$repo" --clobber "${assets[@]}"
    local wanted name
    wanted=$(names "${assets[@]}")
    gh release view "$tag" --repo "$repo" --json assets -q '.assets[].name' |
      while IFS= read -r name; do
        grep -qxF "$name" <<<"$wanted" || gh release delete-asset "$tag" "$name" --repo "$repo" --yes </dev/null
      done
  else
    gh release create "$tag" --repo "$repo" --verify-tag --prerelease=$prerelease \
      --latest=$latest \
      --title "$title" --notes "$notes" "${assets[@]}"
  fi
}

verify() {
  local out state
  out=$(mktemp -d)
  gh release download "$tag" --repo "$repo" --dir "$out"
  (cd "$out" && sha256sum -c SHA256SUMS)
  for f in "${assets[@]}"; do cmp "$f" "$out/$(basename "$f")"; done
  diff <(names "${assets[@]}") <(find "$out" -maxdepth 1 -type f -printf '%f\n' | sort)
  state=$(gh release view "$tag" --repo "$repo" --json isDraft,isPrerelease -q '"\(.isDraft) \(.isPrerelease)"')
  [[ $state == "false $prerelease" ]] || { echo "Release is a draft, or its pre-release flag is not $prerelease" >&2; exit 1; }
}

(cd "$dir" && sha256sum -c SHA256SUMS)
check_bugs
publish
verify
