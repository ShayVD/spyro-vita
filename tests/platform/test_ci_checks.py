#!/usr/bin/env python3
"""The release CI's checks on made-up input, without Docker or a network (#406):
  - tools/ci/notice_versions.py: the VPK's libraries against the notices;
  - tools/ci/check_tag.sh: the tag against SPYRO_APP_VER;
  - tools/ci/build_vpk.sh stops before CMake when the libraries differ (a
    made-up vdpm and cmake);
  - .github/workflows/build.yml parses, builds both VPKs in one pinned image,
    drafts after every other job, and can't publish: its last step is run with
    a made-up gh.
  test_ci_checks.py [REPO]"""
import os
import re
import subprocess
import sys
import tempfile

import yaml

ROOT = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else
                       os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
LIBS = ["vitaGL", "vitaShaRK", "libmathneon", "SceShaccCgExt", "sdl2", "taihen"]
# vdpm list in the CI runs 44064239044 (v1.2.2, 2026-11-17) and 50103688231 (`latest`, 2026-12-17)
V122 = """:: VitaSDK 2026.08 (sequence 2026111584)
vitaGL 0.0.0.r1488.g2bdbe89-1
vitaShaRK 1.7-1
libmathneon 0.0.0.r11.g0faab81-1
SceShaccCgExt 1.0.1-2
sdl2 2.32.8-1
taihen 0.11-1
"""
LATEST = V122.replace("r1488.g2bdbe89", "r1574.ga226645")
fails = 0


def expect(what, good, detail=""):
    global fails
    print(f"{'ok' if good else 'WRONG'}: {what}")
    if not good:
        fails += 1
        if detail:
            print("    " + detail.strip().replace("\n", "\n    "))


def run(cmd, stdin="", env=None):
    r = subprocess.run(cmd, input=stdin, text=True, capture_output=True, env={**os.environ, **(env or {})})
    return r.returncode, r.stdout + r.stderr


def write(path, text, mode=0o644):
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)
    os.chmod(path, mode)


def notices_checks(tmp, notices):
    tool = os.path.join(ROOT, "tools/ci/notice_versions.py")
    path = os.path.join(tmp, "notices.md")

    def case(what, want, says, text=notices, listed=V122, libs=LIBS):
        write(path, text)
        rc, out = run([sys.executable, tool, path, *libs], listed)
        expect(f"notices: {what}", rc == want and says in out, f"exit {rc}, want {want}\n{out}")
        return out

    case("the libraries v1.2.2 was built with", 0, "are the versions the notices name")
    out = case("the image `latest` was on 2026-12-17", 1,
               "vitaGL: the notices name 0.0.0.r1488.g2bdbe89, this SDK has 0.0.0.r1574.ga226645", listed=LATEST)
    expect("notices: ... and nothing else is wrong with it", out.count("notice_versions:") == 1, out)
    case("another build number of the same version", 0, "are the versions", listed=V122.replace("sdl2 2.32.8-1", "sdl2 2.32.8-3"))
    for lib in LIBS:
        line = next(x for x in V122.splitlines() if x.startswith(lib + " "))
        case(f"another {lib}", 1, f"{lib}: the notices name", listed=V122.replace(line, f"{lib} 9.9-1"))
        case(f"no {lib} in the SDK", 1, f"{lib}: the notices name", listed=V122.replace(line + "\n", ""))
        row = next(x for x in notices.splitlines() if f"vdpm `{lib} " in x)
        case(f"no row for {lib}", 1, f"{lib}: goes into the VPK", text=notices.replace(row + "\n", ""))
        case(f"{lib} not asked for", 1, f"{lib}: in the notices, but not", libs=[x for x in LIBS if x != lib])
    case("nothing listed", 1, "this SDK has none", listed="")
    case("a row nobody can read", 1, "row can't be read", text=notices.replace("vdpm `taihen 0.11`", "vdpm `0.11`"))
    case("two rows for one library", 1, "two rows",
         text=notices.replace("| [taiHEN]", "| x | vdpm `sdl2 2.32.8` | zlib | below |\n| [taiHEN]", 1))
    new = notices.replace("vdpm `vitaGL 0.0.0.r1488.g2bdbe89`", "vdpm `vitaGL 0.0.0.r1574.ga226645`")
    case("vitaGL moved, its source commit not", 1, "and the source commit 2bdbe89", text=new, listed=LATEST)
    case("vitaGL moved with its source commit", 0, "are the versions",
         text=new.replace("vitaGL at commit `2bdbe89`", "vitaGL at commit `a226645`"), listed=LATEST)


def tag_checks(tmp):
    tool = os.path.join(ROOT, "tools/ci/check_tag.sh")
    path = os.path.join(tmp, "version.cmake")
    for ver, tag, want in (("01.30", "v1.3.0", 0), ("01.22", "v1.2.2", 0), ("10.05", "v10.0.5", 0),
                           ("01.22", "v1.3.0", 1), ("01.30", "v1.2.2", 1), ("01.30", "v1.3", 1),
                           ("01.30", "1.3.0", 1), ("01.30", "v1.3.0-rc1", 1), ("01.30", "v11.3.0", 1),
                           ("01.30", "", 1), ("1.3", "v1.3.0", 1), ("", "v1.3.0", 1)):
        write(path, f'# made up\nset(SPYRO_APP_VER "{ver}")\n')
        rc, out = run(["bash", tool, tag, path])
        expect(f"tag: {tag or '(none)'} on \"{ver}\" {'passes' if want == 0 else 'is refused'}", rc == want, f"exit {rc}\n{out}")
    write(path, "# no version here\n")
    expect("tag: a file without the version", run(["bash", tool, "v1.3.0", path])[0] == 1)
    with open(os.path.join(ROOT, "cmake/version.cmake"), encoding="utf-8") as f:
        a, b, c = re.search(r'SPYRO_APP_VER "0?(\d+)\.(\d)(\d)"', f.read()).groups()
    rc, out = run(["bash", tool, f"v{a}.{b}.{c}"])
    expect(f"tag: v{a}.{b}.{c} on this tree's cmake/version.cmake", rc == 0, out)


def build_checks(tmp):
    """build_vpk.sh with a vdpm that lists made-up versions and a cmake that only says it was called."""
    sdk = os.path.join(tmp, "sdk")
    os.makedirs(os.path.join(sdk, "bin"))
    write(os.path.join(sdk, "bin", "cmake"), "#!/bin/sh\necho CMAKE CALLED\nexit 77\n", 0o755)
    # this Python, which has PyYAML: without it the script would call apt-get
    write(os.path.join(sdk, "bin", "python3"), f"#!/bin/sh\nexec '{sys.executable}' \"$@\"\n", 0o755)
    for what, listed, want in (("the tested libraries", V122, True), ("`latest`'s vitaGL", LATEST, False)):
        write(os.path.join(sdk, "bin", "list"), listed)
        write(os.path.join(sdk, "bin", "vdpm"), f"#!/bin/sh\ncat '{sdk}/bin/list'\n", 0o755)
        rc, out = run(["bash", os.path.join(ROOT, "tools/ci/build_vpk.sh"), os.path.join(tmp, "out")], env={"VITASDK": sdk})
        expect(f"build: with {what} it {'goes on to' if want else 'stops before'} CMake",
               ("CMAKE CALLED" in out) == want and rc == (77 if want else 1), f"exit {rc}\n{out}")


def workflow_checks(tmp):
    with open(os.path.join(ROOT, ".github/workflows/build.yml"), encoding="utf-8") as f:
        w = yaml.safe_load(f)
    jobs = w["jobs"]
    images = [jobs[j]["container"] for j in ("vita", "vita-unsafe")]
    expect("workflow: both VPKs in one image, by its digest",
           images[0] == images[1] and bool(re.fullmatch(r"vitasdk/vitasdk@sha256:[0-9a-f]{64}", images[0])), str(images))
    draft = jobs["draft-release"]
    expect("workflow: the draft waits for every other job", set(draft["needs"]) == set(jobs) - {"draft-release"}, str(draft["needs"]))
    expect("workflow: only the draft job may write", w["permissions"] == {"contents": "read"} and
           [j for j in jobs if "permissions" in jobs[j]] == ["draft-release"])
    steps = [s for j in jobs.values() for s in j["steps"]]
    used = {s["uses"].split("@")[0] for s in steps if "uses" in s}
    expect("workflow: no action that could make a release",
           used <= {"actions/checkout", "actions/upload-artifact", "actions/download-artifact"}, str(used))
    gh = [s for s in steps if re.search(r"\bgh\b|api\.github\.com|GH_TOKEN|github\.token", str(s))]
    expect("workflow: one step talks to GitHub, the draft's last", gh == draft["steps"][-1:], str(gh))
    tag = [i for i, s in enumerate(draft["steps"]) if "check_tag.sh \"$TAG\"" in s.get("run", "")]
    first = [i for i, s in enumerate(draft["steps"]) if s.get("uses", "").split("@")[0] != "actions/checkout"]
    expect("workflow: the tag is checked first", tag == first[:1] and "TAG" in draft["env"], f"{tag} {first}")
    script = draft["steps"][-1]["run"]
    calls = re.findall(r"\bgh release (\w+)", script)
    expect("workflow: gh only looks, uploads and creates", set(calls) == {"view", "upload", "create"} and
           len(re.findall(r"\bgh\b", script)) == len(calls), str(calls))
    fake = os.path.join(tmp, "gh")
    write(fake, """#!/bin/sh
echo "gh $*" >> "$GH_LOG"
[ "$1 $2" = "release view" ] || exit 0
[ -n "$GH_DRAFT" ] || exit 1
case "$*" in *--json*) echo "$GH_DRAFT" ;; esac
""", 0o755)
    for what, state, want, call in (("no release yet: a draft", "", 0, "gh release create v1.3.0 "),
                                    ("a draft: the files again", "true", 0, "gh release upload v1.3.0 "),
                                    ("a published release: untouched", "false", 1, None)):
        log = os.path.join(tmp, "gh.log")
        write(log, "")
        rc, out = run(["bash", "-e", "-c", script], env={"PATH": tmp + os.pathsep + os.environ["PATH"], "GH_LOG": log,
                      "GH_DRAFT": state, "TAG": "v1.3.0", "GITHUB_SHA": "0" * 40})
        made = [x for x in open(log, encoding="utf-8").read().splitlines() if not x.startswith("gh release view")]
        good = rc == want and (made == [] if call is None else len(made) == 1 and made[0].startswith(call))
        if call and "create" in call:
            good = good and " --draft " in made[0] + " "
        expect(f"workflow: {what}", good, f"exit {rc}\n{out}\n{made}")


def main():
    with open(os.path.join(ROOT, "THIRD_PARTY_NOTICES.md"), encoding="utf-8") as f:
        notices = f.read()
    with tempfile.TemporaryDirectory() as tmp:
        notices_checks(tmp, notices)
        tag_checks(tmp)
        build_checks(tmp)
        workflow_checks(tmp)
    print(f"{fails} wrong" if fails else "all ok")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
