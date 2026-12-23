#!/bin/bash
# Prints full=false if only Markdown changed since BASE, else full=true.
set -euo pipefail
# -z gives raw names; unmodified, Git quotes non-ASCII ones.
files=$(git diff --name-only --no-renames -z "$1" HEAD | tr '\n\0' '?\n')
if grep -qv '\.md$' <<< "$files"; then echo full=true; else echo full=false; fi
