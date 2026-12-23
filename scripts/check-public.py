#!/usr/bin/env python3
"""Check staged changes or every unpublished revision without echoing secret values."""
import argparse
from pathlib import PurePosixPath
import re
import subprocess as sp
import sys


def git(*args):
    return sp.check_output(["git", *args])


blocked = re.compile(r"(?i)(?:^|/)(?:\.cache|\.venv|__pycache__|private-policies|private-inputs|"
                     r"artifacts|local\.toml|inputs|\.env|logs|node_modules|\.ssh|\.aws|local\.build\.toml|"
                     r"return\.key|ReturnSecret\.h|device-id\.sha256|completed-runs\.json|T733XXS9DYF1)(?:/|$)|"
                     r"\.(?:a|o|so|dylib|tar|gz|xz|zst|zip|raw|ipsw|img|dmg|im4p|dbr|macho|efi|dtb|dtbo|"
                     r"bin|fw|mbn|wmfw|ipa|der|key|pem|pfx|p12|pyc|pcap|log|addon|bundle|sqlite|apk|mobileprovision)$")
patterns = {
    "private key": r"-----BEGIN (?:[A-Z0-9 ]+ )?PRIVATE KEY-----",
    "access token": r"\b(?:gh[pousr]_[A-Za-z0-9_]{24,}|github_pat_[a-zA-Z0-9_]{36,}|AKIA[A-Z0-9]{16}|xox[baprs]-[\w-]{16,})",
    "embedded credential": r"(?i)https?://[^\s/@]+:[^\s/]+@|authorization:\s*(?:bearer|basic)\s+[A-Za-z0-9+/=_-]{12,}",
    "literal secret": r"""(?ix)\b(?:password|passwd|secret|token|api_key|access_key|serial_number|unique_chip_id|ecid|udid|wifi_password|psk|return_key)\b\s*[:=]\s*(?:['"][\w+./=-]{6,}['"]|(?:0x)?[\da-f]{9,}\b)""",
    "home directory": r"(?:/home/|/Users/)[a-zA-Z0-9_.-]+/",
    "device address": r"(?i)(?<![a-f0-9:])(?:[0-9a-f]{2}:){5}[0-9a-f]{2}(?![a-f0-9:])",
    "personalized UUID": r"(?i)\b[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}\b",
    "private repository": r"(?i)unixnu-t733-" + "backup",
}
rules = {name: re.compile(expr) for name, expr in patterns.items()}


def check_text(label, text, inherited=None):
    count = 0
    for line, value in enumerate(text.splitlines(), 1):
        for key, rule in rules.items():
            if key == "personalized UUID" and inherited and value in inherited:
                continue
            if key == "personalized UUID" and label.endswith((".inf", ".dsc")) and re.match(r"^\s*(FILE|PLATFORM)_GUID\s*=", value):
                continue
            if rule.search(value):
                print(f"{label}:{line} [{key}]", file=sys.stderr)
                count += 1
    return count


def audit(rev):
    args = ["diff", "--cached"] if rev is None else ["diff-tree", "--root", "-m", "--no-commit-id", "-r", rev]
    listing = git(*args, "--raw", "-z", "--no-renames", "--no-abbrev", "--diff-filter=ACMT").split(b"\0")
    failures = 0
    if rev:
        failures += check_text(rev[:10], git("log", "-1", "--format=%B", rev).decode(errors="replace"))
    for header, name in zip(listing[::2], listing[1::2]):
        path = name.decode("utf-8", errors="strict")
        label = (rev[:10] if rev else "index") + " " + path
        mode, oid = header.split()[1], header.split()[3]
        if blocked.search(path) or any(ord(c) < 32 for c in path):
            print(f"{label} [private or generated path]", file=sys.stderr)
            failures += 1
            continue
        if mode == b"160000":
            continue
        if int(git("cat-file", "-s", oid)) > 2 << 20:
            print(f"{label} [large object]", file=sys.stderr)
            failures += 1
            continue
        data = git("cat-file", "blob", oid)
        try:
            text = data.decode("utf-8")
        except UnicodeDecodeError:
            text = ""
        if b"\0" in data or not text and data or mode == b"120000" and (
                PurePosixPath(text).is_absolute() or ".." in PurePosixPath(text).parts):
            print(f"{label} [binary, encoding or unsafe link]", file=sys.stderr)
            failures += 1
            continue
        # The upstream board already ships public IPSW URLs and fixed
        # template GUIDs. Never allow a new value based on its filename.
        old = header.split()[2]
        inherited = set()
        if old.strip(b"0") and rules["personalized UUID"].search(text) and header.split()[0] != b":160000":
            inherited = set(git("cat-file", "blob", old).decode(errors="replace").splitlines())
        failures += check_text(label, text, inherited)
    return failures


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--range", dest="span", help="BASE..HEAD, including intermediate commits")
    args = parser.parse_args()
    if args.span and not re.fullmatch(r"[A-Za-z0-9_/.-]+\.\.[A-Za-z0-9_/.-]+", args.span):
        parser.error("expected BASE..HEAD")
    commits = git("rev-list", "--reverse", args.span, "--").decode().splitlines() if args.span else [None]
    failures = sum(audit(rev) for rev in commits)
    print(f"Public source review: {len(commits)} revisions, {failures} findings")
    return int(bool(failures))


if __name__ == "__main__":
    sys.exit(main())
