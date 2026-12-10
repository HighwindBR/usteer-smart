#!/usr/bin/env python3
"""LAB-only package hook audit: original CI #90 APK, OpenWrt pinned helper.
Reads local files; shells run only with disposable nonempty IPKG_INSTROOT
and a fake init hook, never with live service, network or APK installation.
"""
import argparse
import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import textwrap

DIR = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("readiness", DIR / "check.py")
gate = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gate)
NAMES = ("post-install", "pre-deinstall", "post-upgrade")
BASE = ("[ -s ${IPKG_INSTROOT}/lib/functions.sh ] || exit 0\n"
        ". ${IPKG_INSTROOT}/lib/functions.sh\n"
        'export root="${IPKG_INSTROOT}"\n'
        'export pkgname="usteer-ng"\n')
SCRIPTS = {
    "post-install": '#!/bin/sh\n[ "${IPKG_NO_SCRIPT}" = "1" ] && exit 0\n' +
                    BASE + "add_group_and_user\ndefault_postinst\n",
    "pre-deinstall": "#!/bin/sh\n" + BASE + "default_prerm\n",
    "post-upgrade": '#!/bin/sh\nexport PKG_UPGRADE=1\n'
                    '[ "${IPKG_NO_SCRIPT}" = "1" ] && exit 0\n' +
                    BASE + "add_group_and_user\ndefault_postinst\n",
}
FAKE_RC = """#!/bin/sh
[ "$1" = "$LAB_ROOT/etc/init.d/usteer" ] || exit 72
case "$2" in enable|disable) ;; *) exit 73;; esac
printf '%s\\n' "$2" >> "$LAB_EVENTS"
"""


def expect(ok, why):
    if not ok:
        raise ValueError(why)


def normal(path, cap=3_000_000):
    expect(path.is_file() and not path.is_symlink(), "missing/linked: " + str(path))
    expect(path.stat().st_size <= cap, "oversized: " + str(path))
    return path.read_text(encoding="utf-8")


def wrappers(meta):
    i = meta.find("\nscripts:\n")
    expect(i >= 0, "original APK control scripts missing")
    section = meta[i:]
    found = re.findall(r"(?m)^  ([a-z]+(?:-[a-z]+)*): \|$", section)
    expect(sorted(found) == sorted(NAMES), "unexpected APK script names")
    out = {}
    for name in NAMES:
        m = re.search(r"(?m)^  " + re.escape(name) +
                      r": \|\n((?:    [^\n]*\n)+)", section)
        expect(m is not None, "control script missing " + name)
        out[name] = textwrap.dedent(m.group(1))
        expect(out[name] == SCRIPTS[name],
               "APK hook deviates from audited wrapper: " + name)
    return out


def source_review(base):
    a = base.find("default_prerm() {")
    b = base.find("add_group_and_user() {", a)
    c = base.find("default_postinst() {")
    d = base.find("include() {", c)
    expect(0 <= a < b and 0 <= c < d, "pinned base-files functions missing")
    prerm, post = base[a:b], base[c:d]
    for needle in ('"$i" stop', '"$i" disable',
                   '"$PKG_UPGRADE" != "1"',
                   '"$root/etc/rc.common" "$root$i" disable'):
        expect(needle in prerm, "changed prerm service semantics: " + needle)
    for needle in ('"$i" start', '"$i" enable',
                   '"$PKG_UPGRADE" != "1"',
                   '"$root/etc/rc.common" "$root$i" enable'):
        expect(needle in post, "changed postinst service semantics: " + needle)
    expect('local root="${IPKG_INSTROOT}"' in prerm and
           'local root="${IPKG_INSTROOT}"' in post,
           "missing disposable-root selector")
    return {"source_live_predeinstall_stop_path": True,
            "source_live_postinstall_start_path": True,
            "live_path_executed": False}


def put(p, body, mode=0o644):
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(body, encoding="utf-8")
    p.chmod(mode)


def isolated_hook(name, scripts, base, filelist, no_script=False, omit_list=False):
    with tempfile.TemporaryDirectory(prefix="w6x-r24-hook-") as directory:
        root = Path(directory).resolve()
        expect(root != Path("/"), "unsafe scratch directory")
        put(root / "lib/functions.sh", base)
        if not omit_list:
            put(root / "lib/apk/packages/usteer-ng.list", filelist)
        put(root / "etc/rc.common", FAKE_RC, 0o755)
        put(root / "etc/init.d/usteer", "#!/bin/sh\nexit 97\n", 0o755)
        script = root / "package-hook.sh"
        put(script, scripts[name], 0o700)
        events = root / "events.txt"
        env = {"PATH": os.environ.get("PATH", "/usr/bin:/bin"),
               "IPKG_INSTROOT": str(root),
               "IPKG_NO_SCRIPT": "1" if no_script else "0",
               "LAB_EVENTS": str(events), "LAB_ROOT": str(root),
               "HOME": str(root), "LC_ALL": "C"}
        p = subprocess.run(["/bin/sh", str(script)], cwd=root, env=env,
                           capture_output=True, text=True, timeout=10, check=False)
        expect(p.returncode == 0,
               "isolated hook failed (" + name + "): " + p.stderr[-500:])
        return events.read_text().splitlines() if events.exists() else []


def audit(ci90, pinned_base, extracted):
    manifest = gate.audit_artifact(ci90)
    expect(manifest["status"] == "PASS", "r24 source/artifact mismatch")
    scripts = wrappers(normal(ci90 / "apk-metadata.txt"))
    base = normal(pinned_base)
    analyzed = source_review(base)
    expect(extracted.is_dir() and not extracted.is_symlink() and
           extracted.resolve() != Path("/"), "unsafe extraction root")
    filelist = normal(extracted / "lib/apk/packages/usteer-ng.list")
    expect("/etc/init.d/usteer" in filelist.splitlines(),
           "actual extracted APK filelist omits /etc/init.d/usteer")
    for path in ("etc/init.d/usteer", "sbin/usteerd"):
        expect((extracted / path).is_file() and
               not (extracted / path).is_symlink(), "missing/linked APK payload " + path)
    observations = {}
    for name, expect_actions in (("post-install", ["enable"]),
                                 ("pre-deinstall", ["disable"]),
                                 ("post-upgrade", ["enable"])):
        observed = isolated_hook(name, scripts, base, filelist)
        expect(observed == expect_actions,
               "unexpected init action " + name + ": " + repr(observed))
        observations[name] = observed
    for name in ("post-install", "post-upgrade"):
        expect(isolated_hook(name, scripts, base, filelist, no_script=True) == [],
               "script bypass failed for " + name)
    for name in ("pre-deinstall", "post-install"):
        expect(isolated_hook(name, scripts, base, filelist, omit_list=True) == [],
               "missing filelist caused service action for " + name)
    return {
        "status": "PASS_SCRATCH_ONLY",
        "reference": "openwrt/openwrt@64900e756efa667774214f9c6b17c113222e01f7",
        "audited_script_names": sorted(scripts),
        "original_candidate_apk_verified": True,
        "sdk_extracted_init_filelist_verified": True,
        "scratch_actions": observations,
        "scratch_guard_tests": "PASS",
        "source_live_service_paths": analyzed,
        "physical_service_lifecycle_verified": False,
        "real_router_database_cloned": False,
        "live_service_started_or_stopped": False,
        "signing_trust_verified": False,
        "physical_rollback_verified": False,
        "installation_authorized": False,
        "release_status": "BLOCKED",
    }


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("ci90", type=Path)
    p.add_argument("pinned_functions", type=Path)
    p.add_argument("extracted_r24", type=Path)
    p.add_argument("--output", type=Path)
    args = p.parse_args()
    try:
        report = audit(args.ci90, args.pinned_functions, args.extracted_r24)
        txt = json.dumps(report, sort_keys=True, indent=2) + "\n"
        if args.output:
            args.output.write_text(txt, encoding="utf-8")
        else:
            sys.stdout.write(txt)
        print("PASS: exact original APK hooks with pinned OpenWrt base-files in scratch")
        print("BLOCKED: no physical service, signing, or recovery approval")
        return 0
    except (ValueError, OSError, UnicodeError) as e:
        print("FAIL_CLOSED: " + str(e), file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
