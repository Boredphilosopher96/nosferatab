#!/usr/bin/env python3
"""Writes engine/text/segment_cases.blood from Chromium's own tests of its script and emoji iterators.
Run from the repository root."""
import pathlib, re, urllib.request

URL = ("https://raw.githubusercontent.com/chromium/chromium/161.0.8219.4/"
       "third_party/blink/renderer/platform/fonts/")
# UScriptCode values, and the numbers of nt.text.EmojiKind.
CODES = {"USCRIPT_COMMON": 0, "USCRIPT_INHERITED": 1, "USCRIPT_ARABIC": 2, "USCRIPT_BENGALI": 4, "USCRIPT_BOPOMOFO": 5, "USCRIPT_DEVANAGARI": 10,
         "USCRIPT_HAN": 17, "USCRIPT_HANGUL": 18, "USCRIPT_HEBREW": 19, "USCRIPT_HIRAGANA": 20, "USCRIPT_LATIN": 25,
         "USCRIPT_MALAYALAM": 26, "USCRIPT_SYRIAC": 34,
         "kText": 0, "kEmojiTextWithVs": 1, "kEmojiEmoji": 2, "kEmojiEmojiWithVs": 3}

def cases(file, call):
    src = urllib.request.urlopen(URL + file).read().decode()
    src = re.sub(r"^\s*//.*$", "", src, flags=re.M)
    for m in re.finditer(r"TEST_[FP]\(\w+,\s*\w+\) \{\s*" + call + r"\((.*?)\);\s*\}", src, re.S):
        runs, text = [], ""
        for lit, name in re.findall(r'"((?:[^"\\]|\\.)*)"|(\bUSCRIPT_\w+|\bk(?:Text|Emoji)\w*)', m.group(1), re.S):
            if name:
                runs.append((text, CODES[name]))
                text = ""
            else:
                lit = re.sub(r"(?:\\x[0-9A-Fa-f]{2})+", lambda x: bytes.fromhex(x[0].replace("\\x", "")).decode(), lit)
                text += re.sub(r"\\U(.{8})|\\u(.{4})|\\(.)", lambda x: chr(int(x[1] or x[2], 16)) if x[1] or x[2]
                               else {"t": "\t", "n": "\n"}.get(x[3], x[3]), lit)
        yield runs

def quote(s):
    return '"' + "".join(c if " " <= c <= "~" and c not in '"\\$' else "$$" if c == "$" else "\\" + c if c in '"\\'
                         else f"\\u{{{ord(c):x}}}" for c in s) + '"'

out = ["/// Runs that Chromium's script_run_iterator_test.cc and symbols_iterator_test.cc expect, written by",
       "/// tools/gen-segment-tests.py. Do not edit.", "namespace nt.text", "",
       "/// A text, then where each run ends and its script or emoji kind.",
       "pub struct SegmentCase { pub text: str, pub ends: Vec<u64>, pub kinds: Vec<u8> }", ""]
for name, file, call in (("script_cases", "script_run_iterator_test.cc", "CHECK_SCRIPT_RUNS"),
                         ("emoji_cases", "symbols_iterator_test.cc", "CheckRuns")):
    out += [f"pub fn {name}() -> Vec<SegmentCase> {{", "    let out: Vec<SegmentCase> = []"]
    n = 0
    for runs in cases(file, call):
        ends, at = [], 0
        for t, _ in runs:
            at += len(t.encode())
            ends.append(at)
        text = "".join(t for t, _ in runs)
        out.append(f"    out.push(SegmentCase {{ text: {quote(text)}, ends: {ends}, kinds: {[k for _, k in runs]} }})")
        n += 1
    out += ["    out", "}", ""]
    print(name, n)
pathlib.Path("engine/text/segment_cases.blood").write_text("\n".join(out).rstrip() + "\n")
