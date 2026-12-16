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
#
# Writes README.txt, the plain text copy of README.md for the release ZIPs.

import os
from pathlib import Path
import re
import textwrap

HERE = Path(__file__).resolve().parents[1]
REPOSITORY = "https://github.com/insolentconstruct/eurorack/blob/drizzlet/"
WIDTH = 78


LINK = r"\[([^\[\]]+)\]\(([^)\s]+)\)"


def plain(text):
    # Button names such as [A] have no target, so they keep their brackets.
    text = re.sub(LINK, r"\1", text)
    return text.replace("**", "").replace("`", "")


def links(markdown):
    """The links as a list for the end, so addresses don't break up the text."""
    out = ["", "Links", "-----", ""]
    for label, target in dict.fromkeys(re.findall(LINK, markdown)):
        if not target.startswith("http"):
            target = REPOSITORY + os.path.normpath("beads/build/" + target)
        label = plain(label)
        out += [f"{label[0].upper()}{label[1:]}:", "  " + target]
    return out


def wrap(text, first="", rest=""):
    return textwrap.wrap(plain(text), WIDTH, initial_indent=first,
                         subsequent_indent=rest, break_long_words=False,
                         break_on_hyphens=False)


def convert(markdown):
    out = []
    for line in markdown.splitlines():
        heading = re.match(r"(#+) (.+)", line)
        item = re.match(r"([*-]|\d+\.) (.+)", line)
        if heading:
            title = plain(heading[2])
            out += [title, ("=" if heading[1] == "#" else "-") * len(title)]
        elif line.startswith("|"):
            cells = [cell.strip() for cell in line.strip("|").split("|")]
            assert len(cells) == 2, line
            if set(line) <= set("|- "):
                continue
            if cells[1]:
                out += wrap(f"{cells[0]}: {cells[1]}", "* ", "  ")
            else:
                out += wrap(cells[0]) + [""]
        elif item:
            mark = item[1] + " "
            out += wrap(item[2], mark, " " * len(mark))
        elif line.startswith("> "):
            out += wrap(line[2:], "  ", "  ")
        else:
            out += wrap(line) or [""]
    return "\n".join(out + links(markdown)) + "\n"


if __name__ == "__main__":
    text = convert((HERE / "README.md").read_text())
    (HERE / "README.txt").write_text(text)
