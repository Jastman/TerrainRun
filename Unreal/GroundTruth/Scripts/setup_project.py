#!/usr/bin/env python3
"""One-command setup and preflight for the Ground Truth project (WS1).

  python3 <abs>/Unreal/GroundTruth/Scripts/setup_project.py            # preflight + dry run of the plugin copy (writes nothing)
  python3 <abs>/Unreal/GroundTruth/Scripts/setup_project.py --apply    # preflight + the real plugin copy (orchestrator only)

This script never builds, cooks, packages or opens Unreal. It checks the machine, runs copy_from_fob.py, scans the
project's own files for anything credential-shaped, and prints the exact build and open commands for this platform.
It reads no token file and never touches Unreal/DroneProtectFOB except through copy_from_fob.py's read-only copy.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import List, Optional, Tuple

GT_ROOT = Path(__file__).resolve().parent.parent
REPO_ROOT = GT_ROOT.parent.parent
UPROJECT = GT_ROOT / "GroundTruth.uproject"
COPY_SCRIPT = Path(__file__).resolve().parent / "copy_from_fob.py"
GIB = 1024 ** 3
BUILD_FLOOR_GIB = 25       # free space needed before a build (PLAN section 9.7: tell Jake below about 20 GiB)

MAC_ENGINE = Path("/Users/Shared/Epic Games/UE_5.8")
WIN_ENGINE = Path(r"C:\Program Files\Epic Games\UE_5.8")   # default Epic Games Launcher location; UNVERIFIED on this project

# Shapes that must never appear in the project's own text files.
SECRET_PATTERNS = [
    (re.compile(r"eyJ[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,}"), "JWT-shaped string"),
    (re.compile(r"(?i)access_token\s*=\s*[A-Za-z0-9._-]{12,}"), "access_token value"),
    (re.compile(r"(?i)bearer\s+[A-Za-z0-9._-]{20,}"), "bearer value"),
    (re.compile(r"(?i)(SecurityToken|ApiKey|API_KEY|SecretKey)\s*=\s*[A-Za-z0-9+/=_-]{8,}"), "key/token assignment"),
]
SCAN_SUFFIXES = {".ini", ".uproject", ".cs", ".h", ".cpp", ".py", ".json", ".md", ".txt"}


def engine_root() -> Path:
    env = os.environ.get("UE_ROOT")
    if env:
        return Path(env)
    return WIN_ENGINE if sys.platform.startswith("win") else MAC_ENGINE


def engine_version(root: Path) -> Optional[str]:
    try:
        v = json.loads((root / "Engine" / "Build" / "Build.version").read_text())
        return f"{v['MajorVersion']}.{v['MinorVersion']}.{v['PatchVersion']}"
    except Exception:  # noqa: BLE001
        return None


def running_unreal_builds() -> List[str]:
    """Processes that mean someone (for example Copilot on the old project) is building or has the editor open."""
    try:
        if sys.platform.startswith("win"):
            out = subprocess.run(["tasklist"], capture_output=True, text=True, check=False).stdout
            names = [ln.split()[0] for ln in out.splitlines() if ln.strip()]
            bad = [n for n in names if n.lower().startswith(("unrealeditor", "unrealbuildtool", "dotnet", "msbuild"))]
            return sorted(set(bad))
        out = subprocess.run(["ps", "-axo", "pid=,comm=,args="], capture_output=True, text=True, check=False).stdout
    except OSError:
        return ["(could not list processes)"]
    hits: List[str] = []
    for ln in out.splitlines():
        parts = ln.split(None, 2)
        if len(parts) < 3:
            continue
        pid, comm, args = parts
        base = os.path.basename(comm)
        if base in ("UnrealEditor", "UnrealEditor-Cmd") or base.startswith("UnrealEditor-Mac") or "UnrealBuildTool" in args \
                or (base == "dotnet" and "Build" in args and "Unreal" in args):
            hits.append(f"{pid} {base}")
    return hits


def scan_for_secrets(paths: List[Path]) -> List[str]:
    findings: List[str] = []
    for root in paths:
        files = [root] if root.is_file() else [p for p in root.rglob("*") if p.is_file()]
        for f in files:
            parts = {x.lower() for x in f.relative_to(GT_ROOT).parts} if f != root else set()
            if f.suffix.lower() not in SCAN_SUFFIXES or parts & {"binaries", "intermediate", "saved", "plugins", "private"}:
                continue
            try:
                text = f.read_text(encoding="utf-8", errors="ignore")
            except OSError:
                continue
            for rx, label in SECRET_PATTERNS:
                if rx.search(text):
                    findings.append(f"{f.relative_to(GT_ROOT)}: {label}")
    return findings


def check_uproject() -> List[str]:
    problems: List[str] = []
    try:
        data = json.loads(UPROJECT.read_text())
    except Exception as e:  # noqa: BLE001
        return [f"cannot parse {UPROJECT.name}: {e}"]
    if data.get("EngineAssociation") != "5.8":
        problems.append(f"EngineAssociation is {data.get('EngineAssociation')!r}, expected '5.8'")
    if "GroundTruth" not in [m.get("Name") for m in data.get("Modules", [])]:
        problems.append("module GroundTruth missing")
    if "CesiumForUnreal" not in [p.get("Name") for p in data.get("Plugins", []) if p.get("Enabled")]:
        problems.append("CesiumForUnreal not enabled")
    for rel in ("Source/GroundTruth/GroundTruth.Build.cs", "Source/GroundTruth.Target.cs", "Source/GroundTruthEditor.Target.cs",
                "Config/DefaultEngine.ini"):
        if not (GT_ROOT / rel).is_file():
            problems.append(f"missing {rel}")
    return problems


def commands_for_platform() -> List[str]:
    up = str(UPROJECT)
    if sys.platform.startswith("win"):
        e = str(engine_root())
        return [
            f'"{e}\\Engine\\Build\\BatchFiles\\Build.bat" GroundTruthEditor Win64 Development -project="{up}" -waitmutex',
            f'"{e}\\Engine\\Binaries\\Win64\\UnrealEditor.exe" "{up}"',
        ]
    e = str(engine_root())
    return [
        f'"{e}/Engine/Build/BatchFiles/Mac/Build.sh" GroundTruthEditor Mac Development -project="{up}" -waitmutex',
        f'"{e}/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "{up}"',
    ]


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--apply", action="store_true", help="run the real plugin copy (orchestrator only); default is a dry run")
    ap.add_argument("--exclude-lib-platforms", default="", help="passed to copy_from_fob.py, e.g. Android,iOS,Linux")
    args = ap.parse_args(argv)

    ok = True

    def report(label: str, passed: bool, detail: str) -> None:
        nonlocal ok
        ok = ok and passed
        print(f"[{'ok' if passed else 'FAIL'}] {label}: {detail}")

    print(f"Project: {GT_ROOT}")
    root = engine_root()
    ver = engine_version(root)
    report("Unreal Engine", ver is not None and ver.startswith("5.8."), f"{root} -> {ver or 'not found (set UE_ROOT)'}")
    free = shutil.disk_usage(str(GT_ROOT)).free
    report("Free disk", free > BUILD_FLOOR_GIB * GIB, f"{free / GIB:.1f} GiB free (floor {BUILD_FLOOR_GIB} GiB; tell Jake below 20 GiB)")
    procs = running_unreal_builds()
    report("No Unreal editor or build running", not procs,
           "none" if not procs else f"{procs} (wait for Copilot or the other session; do not start a build)")
    problems = check_uproject()
    report("uproject, module and target files", not problems, "ok" if not problems else "; ".join(problems))
    # Only the files WS1 owns: other sessions' sources and tests may legitimately contain redaction fixtures.
    own = [UPROJECT, GT_ROOT / "Config", GT_ROOT / "Source" / "GroundTruth.Target.cs", GT_ROOT / "Source" / "GroundTruthEditor.Target.cs",
           COPY_SCRIPT] + [GT_ROOT / "Source" / "GroundTruth" / f"GroundTruth{e}" for e in (".Build.cs", ".cpp", ".h")]
    leaks = scan_for_secrets([p for p in own if p.exists()])
    report("No credential-shaped strings in project files", not leaks, "none" if not leaks else "; ".join(leaks))

    if not ok and args.apply:
        print("\nPreflight failed; not applying the copy.")
        return 2

    cmd = [sys.executable, "-I", str(COPY_SCRIPT)]
    if args.apply:
        cmd.append("--apply")
    if args.exclude_lib_platforms:
        cmd += ["--exclude-lib-platforms", args.exclude_lib_platforms]
    print(f"\nRunning: {' '.join(cmd)}\n")
    sys.stdout.flush()
    rc = subprocess.run(cmd, check=False).returncode
    if rc != 0:
        return rc

    print("\nNext steps (the orchestrator runs these after checking that no build is running and df -h is fine):")
    for c in commands_for_platform():
        print(f"  {c}")
    print("Token: export CESIUM_ION_TOKEN in the launching shell, or put the one-line token in Config/Private/cesium_ion_token.txt (gitignored).")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
