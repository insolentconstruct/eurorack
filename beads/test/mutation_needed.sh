#!/bin/bash
# Prints full=false if only Markdown changed since BASE, else full=true.
set -euo pipefail
files=$(git diff --name-only --no-renames "$1" HEAD)
if grep -qv '\.md$' <<< "$files"; then echo full=true; else echo full=false; fi
