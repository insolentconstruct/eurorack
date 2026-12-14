#!/usr/bin/env python3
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

"""Reject tabs in C/C++ lines added since BASE (env). Existing code is never checked."""
import os
import subprocess
import sys

diff = subprocess.check_output([
    "git", "diff", "--no-ext-diff", "--no-color", "--unified=0",
    os.environ["BASE"], "HEAD", "--", ":(glob)beads/**/*.h", ":(glob)beads/**/*.cc",
    # newlib's sources, copied verbatim for the blobs.
    ":(exclude)beads/blob/libm/**",
], text=True)
in_hunk = False
bad = False
for line in diff.splitlines():
    if line.startswith("diff --git "):
        in_hunk = False
    elif line.startswith("@@ "):
        in_hunk = True
    elif in_hunk and line.startswith("+") and "\t" in line[1:]:
        print("Tab in added C/C++ line: " + repr(line[1:]), file=sys.stderr)
        bad = True
sys.exit(1 if bad else 0)
