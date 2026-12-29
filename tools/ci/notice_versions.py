#!/usr/bin/env python3
"""Are the installed VitaSDK packages the versions THIRD_PARTY_NOTICES.md names
(issue #406)? A VPK built with others would carry a notice, and an LGPL source
commit, of another library than it contains, and libraries no test ran with.

  vdpm list PACKAGE... | tools/ci/notice_versions.py THIRD_PARTY_NOTICES.md PACKAGE...

The versions are the notices' own: each table row whose version cell reads
"vdpm `PACKAGE VERSION`". Every PACKAGE needs such a row and every such row must
be a PACKAGE, so neither list can lose a library unseen. vdpm's build number
(the -1 of 2.32.8-1) isn't compared: the same source, packaged again. The
commit named as vitaGL's source must be its version's. Exit 1 with a line for
each fault, 2 on a wrong call."""
import re
import sys

CELL = re.compile(r"vdpm `([^` ]+) ([^` ]+)`")


def notice_versions(text):
    """{package: version} from the notices' table rows, and the faults found."""
    found, faults = {}, []
    for line in text.splitlines():
        if not line.startswith("|") or "vdpm `" not in line:
            continue
        m = CELL.search(line)
        if not m:
            faults.append(f"the notices' row can't be read (vdpm `PACKAGE VERSION`): {line[:80]}")
        elif m[1] in found:
            faults.append(f"{m[1]}: two rows in the notices")
        else:
            found[m[1]] = m[2]
    m = re.search(r"vitaGL at commit\s+`([0-9a-f]+)`", text)
    if "vitaGL" in found and not (m and found["vitaGL"].endswith(".g" + m[1])):
        faults.append(f"vitaGL: the notices name {found['vitaGL']} and the source commit "
                      f"{m[1] if m else '(none)'}")
    return found, faults


def installed_versions(text):
    """{package: version} from vdpm list's lines ("sdl2 2.32.8-1"; ":: ..." is its header)."""
    return {f[0]: re.sub(r"-[0-9.]+$", "", f[1])
            for f in (line.split() for line in text.splitlines()) if len(f) == 2 and f[0] != "::"}


def check(notices, listed, packages):
    named, faults = notice_versions(notices)
    have = installed_versions(listed)
    for p in packages:
        if p not in named:
            faults.append(f"{p}: goes into the VPK, but no row of the notices names it")
        elif p not in have:
            faults.append(f"{p}: the notices name {named[p]}, this SDK has none")
        elif have[p] != named[p]:
            faults.append(f"{p}: the notices name {named[p]}, this SDK has {have[p]}")
    for p in named:
        if p not in packages:
            faults.append(f"{p}: in the notices, but not one of the packages the build checks")
    return faults


def main():
    if len(sys.argv) < 3:
        print(__doc__, file=sys.stderr)
        return 2
    with open(sys.argv[1], encoding="utf-8") as f:
        notices = f.read()
    faults = check(notices, sys.stdin.read(), sys.argv[2:])
    for x in faults:
        print(f"notice_versions: {x}", file=sys.stderr)
    if not faults:
        print(f"notice_versions: the {len(sys.argv) - 2} libraries are the versions the notices name")
    return 1 if faults else 0


if __name__ == "__main__":
    sys.exit(main())
