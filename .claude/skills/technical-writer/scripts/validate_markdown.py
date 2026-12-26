#!/usr/bin/env python3
"""Checks Markdown files for the usual slips. Reads only.

    python validate_markdown.py <file or folder> ...
"""

import re
import sys
from pathlib import Path

VAGUE_LINKS = {"click here", "here", "read more", "more", "link", "this"}
NARRATION = re.compile(r"\b(one day later|a day later|days later|shortly after|as you know|simply|basically)\b", re.I)


def check(path):
    lines = path.read_text(encoding="utf-8").splitlines()
    found = []
    start = 0
    if lines and lines[0] == "---" and "---" in lines[1:]:
        start = lines.index("---", 1) + 1   # front matter

    level = titles = fence = 0
    for number, line in enumerate(lines[start:], start + 1):
        def add(what):
            found.append((number, what))

        strange = sorted({c for c in line if ord(c) > 126})
        if strange:
            add("not ASCII: " + " ".join("U+%04X" % ord(c) for c in strange))
        if line.strip().startswith("```"):
            fence = 0 if fence else number
            continue
        if fence:
            continue
        heading = re.match(r"(#{1,6})\s+(.+)", line)
        if heading:
            depth = len(heading.group(1))
            titles += depth == 1
            if level and depth > level + 1:
                add("heading level skipped: %d to %d" % (level, depth))
            level = depth
        # What stands in backticks is quoted.
        text = re.sub(r"`[^`]*`", "", line)
        for match in re.finditer(r"(!?)\[([^\]]*)\]\(([^)]*)\)", text):
            picture, name, target = match.groups()
            if not name.strip():
                add("picture without a text" if picture else "link without a text")
            elif not picture and name.strip().lower() in VAGUE_LINKS:
                add("link text says nothing: " + name)
            file = target.split("#")[0].split(" ")[0]
            if not target.strip():
                add("link without a target")
            elif file and not re.match(r"[a-z]+:|/", file, re.I) and not (path.parent / file).exists():
                add("link to a file that is not there: " + file)
        for match in NARRATION.finditer(text):
            add("narration or filler: " + match.group(0))
    if fence:
        found.append((fence, "code block never closed"))
    if titles > 1:
        found.append((1, "%d top headings" % titles))
    return sorted(found)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    files = []
    for name in sys.argv[1:]:
        path = Path(name)
        if not path.exists():
            sys.exit("Not there: " + name)
        files += sorted(path.rglob("*.md")) if path.is_dir() else [path]
    total = 0
    for path in files:
        for number, what in check(path):
            print("%s:%d: %s" % (path.as_posix(), number, what))
            total += 1
    print("%d files, %d hits" % (len(files), total))
    sys.exit(1 if total else 0)


if __name__ == "__main__":
    main()
