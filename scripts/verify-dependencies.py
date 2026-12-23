#!/usr/bin/env python3
"""Check public Git pins without checking out firmware blobs or touching a device."""
import argparse
import json
from pathlib import Path
import re
import subprocess as sp
import tempfile
import tomllib

ROOT = Path(__file__).resolve().parents[1]


def git(repo, *args):
    return sp.check_output(['git', '-C', repo, *args], text=True).strip()


def links(repo, rev):
    return {row.split('\t', 1)[1]: row.split()[2]
            for row in git(repo, 'ls-tree', '-r', rev).splitlines()
            if row.startswith('160000 ')}


def verify(repo, rev, name, cache, seen, parents=()):
    """Audit each edge. Fetch only the locked revision and .gitmodules as needed."""
    key = (repo, rev)
    if key in parents or not re.fullmatch(r'https://(?:github|gitlab)\.com/[\w.-]+/[\w.-]+/?', repo):
        raise ValueError('Unexpected remote or cyclic dependency under ' + name)
    if not re.fullmatch('[a-f0-9]{40}', rev):
        raise ValueError('Invalid commit for ' + name)
    if key not in seen:
        path = cache / str(len(seen))
        git(cache, 'init', '-q', path)
        git(path, 'remote', 'add', 'origin', repo)
        git(path, 'config', 'remote.origin.promisor', 'true')
        git(path, 'config', 'remote.origin.partialclonefilter', 'blob:none')
        git(path, 'fetch', '-q', '--depth=1', '--filter=blob:none', 'origin', rev)
        if git(path, 'rev-parse', 'FETCH_HEAD^{commit}') != rev:
            raise ValueError('Remote revision mismatch for ' + name)
        seen[key] = path
    path = seen[key]
    print(name, rev, repo, flush=True)
    children = links(path, rev)
    if not children:
        return
    config = ['config', '--blob', rev + ':.gitmodules']
    for entry in git(path, *config, '--get-regexp', r'^submodule\..*\.path$').splitlines():
        field, child = entry.split(' ', 1)
        if child in children:
            url = git(path, *config, '--get', field[:-4] + 'url')
            verify(url, children.pop(child), name + '/' + child, cache, seen, (*parents, key))
    if children:
        raise ValueError('Unmapped gitlinks under ' + name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--uefi-only', action='store_true')
    args = parser.parse_args()
    repositories = json.loads((ROOT / 'support/repositories.json').read_text())['repositories']
    pins = {row['name']: row for row in repositories}
    board = tomllib.loads((ROOT / 'feeds.toml').read_text())['source']
    soc, = (row for row in board if row['name'] == 'sm7325')
    versions = {
        'unixnu-mu-silicium': (ROOT / 'support/Mu-Silicium.rev').read_text().strip(),
        'unixnu-core': (ROOT / 'support/UniXNU.rev').read_text().strip(),
        'unixnu-sm7325-common': soc['commit'],
        'unixnu-sm-t733': git(ROOT, 'rev-parse', 'HEAD'),
    }
    lock = tomllib.loads((ROOT / 'unixnu.lock').read_text())['source']
    if lock['sm7325']['commit'] != soc['commit']:
        raise ValueError('SM7325 lock mismatch')
    with tempfile.TemporaryDirectory() as tmp:
        seen = {}
        for name, commit in versions.items():
            if args.uefi_only and name != 'unixnu-mu-silicium':
                continue
            row = pins[name]
            if name != 'unixnu-sm-t733' and row.get('adaptation_commit') != commit:
                raise ValueError('Repository manifest mismatch for ' + name)
            verify(row['url'].removesuffix('.git') + '.git', commit, name, Path(tmp), seen)
        print(len(seen), 'distinct public repository revisions retrieved')


if __name__ == '__main__':
    main()
