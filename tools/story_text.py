"""Puts Story Mode text into the language files.

    python tools/story_text.py tools/story_text/mission_1.txt

The input is blocks of three lines: the key, its English, its Simplified Chinese (blank lines between blocks are
skipped, # starts a comment). Each key is written into the Story Mode section at the end of language_en.txt and
language_zh-CN.txt, in the same place in both; a key already there is replaced, so a file can be run again after an edit.
"""
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HEADER = ["# ----------------------------------------------------------------------",
          "# Story Mode",
          "# ----------------------------------------------------------------------"]


def read_blocks(path):
    with open(path, encoding="utf-8-sig") as f:
        lines = [ln.rstrip("\r\n") for ln in f if ln.strip() and not ln.startswith("#")]
    if len(lines) % 3:
        sys.exit(f"{path}: {len(lines)} lines, not blocks of three")
    return [(lines[i], lines[i + 1], lines[i + 2]) for i in range(0, len(lines), 3)]


def put(lang_file, pairs):
    path = os.path.join(ROOT, "data", "language", lang_file)
    with open(path, encoding="utf-8", newline="") as f:
        text = f.read()
    lines = text.split("\r\n")
    if lines and lines[-1] == "":
        lines.pop()
    if HEADER[1] not in lines:
        lines += [""] + HEADER
    index = {ln.split("\t", 1)[0]: i for i, ln in enumerate(lines) if "\t" in ln and not ln.startswith("#")}
    for key, value in pairs:
        if "\t" in value or "\n" in value:
            sys.exit(f"{key}: a tab or line break in its text")
        if key in index:
            lines[index[key]] = f"{key}\t{value}"
        else:
            lines.append(f"{key}\t{value}")
            index[key] = len(lines) - 1
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write("\r\n".join(lines) + "\r\n")


if __name__ == "__main__":
    for arg in sys.argv[1:]:
        blocks = read_blocks(arg)
        put("language_en.txt", [(k, en) for k, en, zh in blocks])
        put("language_zh-CN.txt", [(k, zh) for k, en, zh in blocks])
        print(f"{arg}: {len(blocks)} keys")
