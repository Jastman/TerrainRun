#!/usr/bin/env python3
"""Copy the Cesium for Unreal plugin from the old FOB project into Unreal/GroundTruth (Ground Truth, WS1).

Safety model (all of it is enforced in code and covered by --self-test):
  * DRY RUN BY DEFAULT. Nothing is written unless --apply is given. --apply is run by the orchestrator, not by sessions.
  * Plain file copy of the WORKING TREE of Unreal/DroneProtectFOB/Plugins/CesiumForUnreal. Never uses git (the working tree
    holds uncommitted patches and untracked files that a git-based copy would drop).
  * Excludes Binaries/, Intermediate/, Saved/, DerivedDataCache/ (at any depth) and credential-looking files. Excluded
    directories are pruned, so they are never listed, stat-ed or read. Symlinks are skipped, never followed.
  * Refuses to write outside Unreal/GroundTruth (realpath check on the destination and on every file), refuses a
    destination inside or equal to the source, and only writes the manifest under Unreal/GroundTruth or Docs/GroundTruth.
  * Never deletes anything. Extra files already in the destination are reported, not removed.
  * --apply refuses unless free space after the copy stays above 25 GiB (override flag for Jake's own use) and prints
    `df -h` before and after.
  * Idempotent: files whose size and SHA-256 already match are skipped. Re-running after the source changed re-copies only
    the changed files. The source is snapshotted per run; it is never re-copied automatically.
  * Writes a manifest (path, size, SHA-256 per file) to Docs/GroundTruth/COPY_MANIFEST.json.

Usage (absolute paths; the script locates itself, so the working directory does not matter):
  python3 .../Scripts/copy_from_fob.py                       # dry run: counts, sizes, per-platform lib sizes
  python3 .../Scripts/copy_from_fob.py --list                # dry run, every file path and size
  python3 .../Scripts/copy_from_fob.py --hash --write-manifest   # dry run that also hashes sources and writes the plan manifest
  python3 .../Scripts/copy_from_fob.py --apply               # orchestrator only, after reviewing the dry run
  python3 .../Scripts/copy_from_fob.py --self-test           # unit tests (temp directories only)

Option: --exclude-lib-platforms Android,iOS,Linux skips those Source/ThirdParty/lib/<Platform>-* folders (about 440 MiB).
Default is to copy all platforms, as the brief says; the UE build only reads the lib folder of the platform it builds.
"""

from __future__ import annotations

import argparse
import fnmatch
import hashlib
import json
import os
import shutil
import subprocess
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable, Dict, Iterable, List, Optional, Tuple

GIB = 1024 ** 3
MIN_FREE_AFTER_COPY_BYTES = 25 * GIB
CHUNK = 1024 * 1024
PART_SUFFIX = ".gt-copy-part"
MANIFEST_SCHEMA = 1

# Directory names never copied or entered, at any depth (compared case-insensitively: macOS and Windows are case-insensitive).
EXCLUDED_DIR_NAMES = frozenset(
    n.lower() for n in ("Binaries", "Intermediate", "Saved", "DerivedDataCache", ".git", ".svn", "__pycache__")
)

# File name patterns never copied (matched case-insensitively against the base name). Credential-looking files and local caches.
# Real plugin sources such as SelectCesiumIonToken.cpp and CesiumIonTokenTroubleshooting.cpp must NOT match (they are code).
EXCLUDED_FILE_PATTERNS = (
    ".ds_store",
    "._*",
    "*.pyc",
    "*.sqlite",
    "*.sqlite-*",
    "*.db",
    "*.log",
    ".env",
    ".env.*",
    "*.pem",
    "*.key",
    "*.p12",
    "*.pfx",
    "*.token",
    "cesium_ion_token*",
    "*ion_token*.txt",
    "*iontoken*.txt",
    "*secret*",
    "*credential*",
)


class Refused(Exception):
    """A safety rule stopped the run. Nothing was written."""


@dataclass(frozen=True)
class Layout:
    repo_root: Path
    gt_root: Path        # Unreal/GroundTruth
    source: Path         # Unreal/DroneProtectFOB/Plugins/CesiumForUnreal (read only)
    dest: Path           # Unreal/GroundTruth/Plugins/CesiumForUnreal
    manifest: Path       # Docs/GroundTruth/COPY_MANIFEST.json

    @property
    def docs_root(self) -> Path:
        return self.repo_root / "Docs" / "GroundTruth"


def real_layout() -> Layout:
    gt_root = Path(__file__).resolve().parent.parent
    repo_root = gt_root.parent.parent
    if gt_root.name != "GroundTruth" or gt_root.parent.name != "Unreal":
        raise Refused(f"Script is not located in Unreal/GroundTruth/Scripts (found {gt_root}).")
    return Layout(
        repo_root=repo_root,
        gt_root=gt_root,
        source=repo_root / "Unreal" / "DroneProtectFOB" / "Plugins" / "CesiumForUnreal",
        dest=gt_root / "Plugins" / "CesiumForUnreal",
        manifest=repo_root / "Docs" / "GroundTruth" / "COPY_MANIFEST.json",
    )


# --------------------------------------------------------------------------------------------------------------------
# Path safety
# --------------------------------------------------------------------------------------------------------------------

def _is_within(child: Path, parent: Path) -> bool:
    try:
        child.relative_to(parent)
        return True
    except ValueError:
        return False


def _resolve_lenient(p: Path) -> Path:
    """realpath of p even if it does not exist yet (resolves the deepest existing ancestor, then appends the rest)."""
    p = Path(os.path.abspath(str(p)))
    tail: List[str] = []
    while not p.exists() and p != p.parent:
        tail.append(p.name)
        p = p.parent
    resolved = Path(os.path.realpath(str(p)))
    for name in reversed(tail):
        resolved = resolved / name
    return resolved


def check_dest(layout: Layout, dest: Path) -> Path:
    """Return the resolved destination or raise Refused. dest must be strictly inside Unreal/GroundTruth."""
    gt = Path(os.path.realpath(str(layout.gt_root)))
    src = Path(os.path.realpath(str(layout.source)))
    resolved = _resolve_lenient(dest)
    if resolved == gt:
        raise Refused(f"Destination {dest} is the project root itself; choose a folder inside it (for example Plugins/CesiumForUnreal).")
    if not _is_within(resolved, gt):
        raise Refused(f"Destination {dest} resolves to {resolved}, which is outside {gt}. Refusing to write outside Unreal/GroundTruth.")
    if resolved == src or _is_within(resolved, src) or _is_within(src, resolved):
        raise Refused(f"Destination {resolved} overlaps the read-only source {src}.")
    return resolved


def check_manifest_path(layout: Layout, manifest: Path) -> Path:
    gt = Path(os.path.realpath(str(layout.gt_root)))
    docs = Path(os.path.realpath(str(layout.docs_root)))
    resolved = _resolve_lenient(manifest)
    if not (_is_within(resolved, gt) or _is_within(resolved, docs)):
        raise Refused(f"Manifest path {manifest} is outside Unreal/GroundTruth and Docs/GroundTruth.")
    src = Path(os.path.realpath(str(layout.source)))
    if _is_within(resolved, src):
        raise Refused(f"Manifest path {manifest} is inside the read-only source tree.")
    return resolved


def safe_target(dest_resolved: Path, rel: str) -> Path:
    """Destination file path for a relative posix path; refuses anything that would leave dest (.., absolute, symlinks)."""
    if rel.startswith("/") or ".." in Path(rel).parts or (len(rel) > 1 and rel[1] == ":"):
        raise Refused(f"Unsafe relative path in plan: {rel!r}")
    target = dest_resolved.joinpath(*rel.split("/"))
    if not _is_within(_resolve_lenient(target), dest_resolved):
        raise Refused(f"{target} resolves outside the destination (symlink?). Refusing.")
    return target


# --------------------------------------------------------------------------------------------------------------------
# Planning (read-only walk of the source)
# --------------------------------------------------------------------------------------------------------------------

def excluded_file(name: str) -> Optional[str]:
    lower = name.lower()
    for pat in EXCLUDED_FILE_PATTERNS:
        if fnmatch.fnmatchcase(lower, pat):
            return pat
    return None


@dataclass
class Plan:
    files: List[Tuple[str, int]] = field(default_factory=list)  # (posix rel path, size) sorted
    skipped_symlinks: List[str] = field(default_factory=list)
    excluded_dirs_seen: List[str] = field(default_factory=list)   # rel paths of pruned dirs (never entered)
    excluded_files: List[Tuple[str, str]] = field(default_factory=list)  # (rel path, pattern)
    excluded_lib_dirs: List[str] = field(default_factory=list)

    @property
    def total_bytes(self) -> int:
        return sum(s for _, s in self.files)


def build_plan(source: Path, exclude_lib_platforms: Iterable[str] = ()) -> Plan:
    if not (source / "CesiumForUnreal.uplugin").is_file():
        raise Refused(f"{source} does not look like the CesiumForUnreal plugin (no CesiumForUnreal.uplugin).")
    lib_prefixes = tuple(p.strip().lower() + "-" for p in exclude_lib_platforms if p.strip())
    plan = Plan()
    for dirpath, dirnames, filenames in os.walk(source, followlinks=False):
        here = Path(dirpath)
        rel_dir = here.relative_to(source).as_posix()
        rel_dir = "" if rel_dir == "." else rel_dir
        keep: List[str] = []
        for d in sorted(dirnames):
            rel = f"{rel_dir}/{d}" if rel_dir else d
            full = here / d
            if full.is_symlink():
                plan.skipped_symlinks.append(rel)
            elif d.lower() in EXCLUDED_DIR_NAMES:
                plan.excluded_dirs_seen.append(rel)          # pruned: never entered, never read
            elif lib_prefixes and rel_dir == "Source/ThirdParty/lib" and d.lower().startswith(lib_prefixes):
                plan.excluded_lib_dirs.append(rel)
            else:
                keep.append(d)
        dirnames[:] = keep
        for f in sorted(filenames):
            rel = f"{rel_dir}/{f}" if rel_dir else f
            full = here / f
            if full.is_symlink():
                plan.skipped_symlinks.append(rel)
                continue
            pat = excluded_file(f)
            if pat:
                plan.excluded_files.append((rel, pat))
                continue
            if not full.is_file():
                continue
            plan.files.append((rel, full.stat().st_size))
    plan.files.sort()
    return plan


# --------------------------------------------------------------------------------------------------------------------
# Disk
# --------------------------------------------------------------------------------------------------------------------

def _nearest_existing(p: Path) -> Path:
    p = Path(os.path.abspath(str(p)))
    while not p.exists() and p != p.parent:
        p = p.parent
    return p


def free_bytes(path: Path) -> int:
    return shutil.disk_usage(str(_nearest_existing(path))).free


def print_df(label: str, path: Path) -> None:
    anchor = _nearest_existing(path)
    print(f"--- df -h ({label}) for {anchor}")
    if shutil.which("df"):
        subprocess.run(["df", "-h", str(anchor)], check=False)
    else:
        u = shutil.disk_usage(str(anchor))
        print(f"total {u.total / GIB:.1f} GiB, used {u.used / GIB:.1f} GiB, free {u.free / GIB:.1f} GiB")
    sys.stdout.flush()


# --------------------------------------------------------------------------------------------------------------------
# Hashing, copying, manifest
# --------------------------------------------------------------------------------------------------------------------

def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            chunk = f.read(CHUNK)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def copy_one(src: Path, target: Path, expected_size: int) -> str:
    """Copy src to target via a temp file in the same folder; return the source SHA-256 (hashed while reading)."""
    target.parent.mkdir(parents=True, exist_ok=True)
    part = target.with_name(target.name + PART_SUFFIX)
    h = hashlib.sha256()
    n = 0
    try:
        with open(src, "rb") as fin, open(part, "wb") as fout:
            while True:
                chunk = fin.read(CHUNK)
                if not chunk:
                    break
                h.update(chunk)
                fout.write(chunk)
                n += len(chunk)
            fout.flush()
            os.fsync(fout.fileno())
        if n != expected_size or os.path.getsize(src) != n:
            raise Refused(f"{src} changed while it was being copied (planned {expected_size} bytes, read {n}). Re-run.")
        shutil.copymode(src, part)
        os.utime(part, ns=(os.stat(src).st_atime_ns, os.stat(src).st_mtime_ns))
        os.replace(part, target)
    except BaseException:
        if part.exists():
            part.unlink()  # our own temp file only
        raise
    return h.hexdigest()


def tree_hash(entries: List[dict]) -> str:
    h = hashlib.sha256()
    for e in entries:
        h.update(f"{e['path']}\0{e['size']}\0{e['sha256']}\n".encode("utf-8"))
    return h.hexdigest()


def read_uplugin_version(source: Path) -> Dict[str, str]:
    try:
        data = json.loads((source / "CesiumForUnreal.uplugin").read_text(encoding="utf-8"))
        return {"VersionName": str(data.get("VersionName")), "Version": str(data.get("Version")),
                "EngineVersion": str(data.get("EngineVersion"))}
    except Exception as e:  # noqa: BLE001 - informational only
        return {"error": str(e)}


def write_manifest(layout: Layout, manifest_path: Path, status: str, entries: List[dict], plan: Plan,
                   exclude_lib_platforms: Iterable[str], note: str) -> None:
    doc = {
        "schema": MANIFEST_SCHEMA,
        "status": status,
        "generated_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "tool": "Unreal/GroundTruth/Scripts/copy_from_fob.py",
        "note": note,
        "source_root": layout.source.relative_to(layout.repo_root).as_posix(),
        "dest_root": layout.dest.relative_to(layout.repo_root).as_posix() if _is_within(layout.dest, layout.repo_root) else "(custom destination)",
        "plugin": read_uplugin_version(layout.source),
        "copy_method": "plain file copy of the working tree (no git)",
        "excluded_dir_names": sorted(EXCLUDED_DIR_NAMES),
        "excluded_file_patterns": list(EXCLUDED_FILE_PATTERNS),
        "excluded_lib_platforms": [p for p in exclude_lib_platforms if p.strip()],
        "skipped_symlinks": plan.skipped_symlinks,
        "file_count": len(entries),
        "total_bytes": sum(e["size"] for e in entries),
        "tree_sha256": tree_hash(entries),
        "files": entries,
    }
    manifest_path.parent.mkdir(parents=True, exist_ok=True)
    tmp = manifest_path.with_name(manifest_path.name + PART_SUFFIX)
    tmp.write_text(json.dumps(doc, indent=1) + "\n", encoding="utf-8")
    os.replace(tmp, manifest_path)


# --------------------------------------------------------------------------------------------------------------------
# Commands
# --------------------------------------------------------------------------------------------------------------------

def human(n: int) -> str:
    return f"{n / GIB:.2f} GiB" if n >= GIB else f"{n / (1024 * 1024):.1f} MiB"


def summarize(plan: Plan, layout: Layout, list_files: bool) -> None:
    print(f"Source (read only): {layout.source}")
    print(f"Destination:        {layout.dest}")
    print(f"Files to copy:      {len(plan.files)}")
    print(f"Total size:         {plan.total_bytes} bytes ({human(plan.total_bytes)}; {plan.total_bytes / 1e9:.3f} GB decimal)")
    by_top: Dict[str, List[int]] = {}
    for rel, size in plan.files:
        parts = rel.split("/")
        key = "/".join(parts[:3]) if rel.startswith("Source/ThirdParty/") and len(parts) > 3 else (parts[0] if len(parts) > 1 else "(plugin root files)")
        if rel.startswith("Source/ThirdParty/lib/") and len(parts) > 4:
            key = "/".join(parts[:4])
        slot = by_top.setdefault(key, [0, 0])
        slot[0] += 1
        slot[1] += size
    print("By folder:")
    for key in sorted(by_top):
        c, s = by_top[key]
        print(f"  {key:<52} {c:>6} files {human(s):>12}")
    print(f"Excluded directories (pruned, never entered): {plan.excluded_dirs_seen or 'none present'}")
    print(f"Excluded files (credential-looking or cache): {[r for r, _ in plan.excluded_files] or 'none present'}")
    print(f"Excluded lib platform folders:               {plan.excluded_lib_dirs or 'none (all platforms are copied)'}")
    print(f"Skipped symlinks:                            {plan.skipped_symlinks or 'none'}")
    if list_files:
        print("File list (path, bytes):")
        for rel, size in plan.files:
            print(f"  {rel}  {size}")
    sys.stdout.flush()


def existing_extras(dest_resolved: Path, plan: Plan) -> List[str]:
    if not dest_resolved.exists():
        return []
    planned = {rel for rel, _ in plan.files}
    extras: List[str] = []
    for dirpath, dirnames, filenames in os.walk(dest_resolved, followlinks=False):
        dirnames[:] = [d for d in dirnames if d.lower() not in EXCLUDED_DIR_NAMES]  # build output is expected there later
        for f in filenames:
            rel = (Path(dirpath) / f).relative_to(dest_resolved).as_posix()
            if rel not in planned and not f.endswith(PART_SUFFIX):
                extras.append(rel)
    return sorted(extras)


def run(layout: Layout, args: argparse.Namespace, free_fn: Callable[[Path], int] = free_bytes,
        df_fn: Callable[[str, Path], None] = print_df) -> int:
    dest_resolved = check_dest(layout, Path(args.dest) if args.dest else layout.dest)
    manifest_resolved = check_manifest_path(layout, Path(args.manifest) if args.manifest else layout.manifest)
    # Re-point the layout at the validated destination so everything below uses the checked path.
    layout = Layout(layout.repo_root, layout.gt_root, layout.source, dest_resolved, layout.manifest)
    excl_platforms = [p for p in (args.exclude_lib_platforms or "").split(",") if p.strip()]

    plan = build_plan(layout.source, excl_platforms)
    summarize(plan, layout, args.list)
    for rel, _ in plan.files:  # every planned path must stay inside the destination
        safe_target(dest_resolved, rel)

    if not args.apply:
        print("\nDRY RUN: nothing was copied or written (use --apply, orchestrator only).")
        entries: List[dict] = []
        if args.hash or args.write_manifest:
            print("Hashing sources (read only)...")
            for rel, size in plan.files:
                entries.append({"path": rel, "size": size, "sha256": sha256_file(layout.source.joinpath(*rel.split("/")))})
            print(f"tree sha256: {tree_hash(entries)}")
        if args.write_manifest:
            write_manifest(layout, manifest_resolved, "dry-run-plan (NOT copied)", entries, plan, excl_platforms,
                           "Planned copy only. Nothing has been copied; --apply overwrites this file with status 'applied'.")
            print(f"Wrote plan manifest: {manifest_resolved}")
        df_fn("dry run", dest_resolved)
        return 0

    # ---- apply ----
    df_fn("before", dest_resolved)
    extras = existing_extras(dest_resolved, plan)

    # Work out what actually needs writing (idempotence) before checking disk.
    entries = []
    to_write: List[Tuple[str, int]] = []
    unchanged = 0
    for rel, size in plan.files:
        target = safe_target(dest_resolved, rel)
        if target.is_file() and target.stat().st_size == size:
            src_hash = sha256_file(layout.source.joinpath(*rel.split("/")))
            if sha256_file(target) == src_hash:
                entries.append({"path": rel, "size": size, "sha256": src_hash})
                unchanged += 1
                continue
        to_write.append((rel, size))
    need = sum(s for _, s in to_write)
    free_now = free_fn(dest_resolved)
    free_after = free_now - need
    print(f"\nTo copy: {len(to_write)} files, {human(need)}; unchanged (already identical): {unchanged}")
    print(f"Free space now {human(free_now)}; after the copy {human(free_after)}; required to stay above {human(MIN_FREE_AFTER_COPY_BYTES)}.")
    if free_after < MIN_FREE_AFTER_COPY_BYTES:
        if args.i_accept_low_disk:
            print("WARNING: below the 25 GiB floor, continuing because --i-accept-low-disk was given.")
        else:
            raise Refused(
                f"Free space after the copy would be {human(free_after)} (floor {human(MIN_FREE_AFTER_COPY_BYTES)}). "
                "Free some space, use --exclude-lib-platforms Android,iOS,Linux to copy less, or (Jake only) pass --i-accept-low-disk.")

    copied = 0
    for i, (rel, size) in enumerate(to_write, 1):
        src = layout.source.joinpath(*rel.split("/"))
        target = safe_target(dest_resolved, rel)
        digest = copy_one(src, target, size)
        if not args.no_verify and sha256_file(target) != digest:
            raise Refused(f"Verification failed for {rel}: destination hash differs from source hash.")
        entries.append({"path": rel, "size": size, "sha256": digest})
        copied += 1
        if i % 500 == 0 or i == len(to_write):
            print(f"  copied {i}/{len(to_write)}")
            sys.stdout.flush()
    entries.sort(key=lambda e: e["path"])
    write_manifest(layout, manifest_resolved, "applied", entries, plan, excl_platforms,
                   "Snapshot of the old working tree at copy time. Never re-copied automatically.")
    print(f"\nCopied {copied} files, {unchanged} already identical. Manifest: {manifest_resolved}")
    if extras:
        print(f"Note: {len(extras)} files in the destination are not in the source plan (left in place, nothing deleted): {extras[:10]}{' ...' if len(extras) > 10 else ''}")
    df_fn("after", dest_resolved)
    return 0


# --------------------------------------------------------------------------------------------------------------------
# Self test (temp directories only; never touches the real source or destination)
# --------------------------------------------------------------------------------------------------------------------

def self_test() -> int:
    import contextlib
    import io
    import tempfile
    import unittest
    from unittest import mock

    def make_tree(root: Path) -> Layout:
        repo = root / "repo"
        src = repo / "Unreal" / "DroneProtectFOB" / "Plugins" / "CesiumForUnreal"
        gt = repo / "Unreal" / "GroundTruth"
        files = {
            "CesiumForUnreal.uplugin": b'{"VersionName":"9.9.9","Version":1,"EngineVersion":"5.8.0"}',
            "Config/Engine.ini": b"[HTTP]\n",
            "Source/CesiumRuntime/Private/A.cpp": b"int a;\n",
            "Source/CesiumEditor/Private/SelectCesiumIonToken.cpp": b"// code, not a credential\n",
            "Source/CesiumEditor/Private/CesiumIonTokenTroubleshooting.h": b"// code\n",
            "Source/ThirdParty/lib/Darwin-universal-Release/libx.a": b"darwin" * 100,
            "Source/ThirdParty/lib/Windows-AMD64-Release/x.lib": b"win" * 100,
            "Source/ThirdParty/lib/Android-aarch64-Release/libx.a": b"android" * 100,
            "Binaries/Mac/libCesium.dylib": b"BIN",
            "Intermediate/Build/x.o": b"OBJ",
            "Saved/Config/cesium_ion_token.txt": b"SHOULD-NEVER-BE-READ",
            "Source/Nested/Saved/inner.txt": b"NESTED-SAVED",
            "Source/Nested/Binaries/inner.bin": b"NESTED-BIN",
            "DerivedDataCache/ddc.bin": b"DDC",
            "cesium_ion_token": b"SECRET",
            "Config/my_ion_token.txt": b"SECRET",
            ".env": b"SECRET=1",
            "Resources/key.pem": b"PEM",
            "Resources/.DS_Store": b"ds",
        }
        for rel, data in files.items():
            p = src / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data)
        (gt / "Scripts").mkdir(parents=True)
        (repo / "Docs" / "GroundTruth").mkdir(parents=True)
        return Layout(repo, gt, src, gt / "Plugins" / "CesiumForUnreal", repo / "Docs" / "GroundTruth" / "COPY_MANIFEST.json")

    def ns(**kw) -> argparse.Namespace:
        base = dict(apply=False, list=False, hash=False, write_manifest=False, dest=None, manifest=None,
                    exclude_lib_platforms="", i_accept_low_disk=False, no_verify=False)
        base.update(kw)
        return argparse.Namespace(**base)

    def quiet(fn, *a, **k):
        with contextlib.redirect_stdout(io.StringIO()):
            return fn(*a, **k)

    def snapshot(root: Path) -> List[str]:
        return sorted(p.relative_to(root).as_posix() for p in root.rglob("*"))

    nodf = lambda label, path: None  # noqa: E731
    big_free = lambda p: 500 * GIB  # noqa: E731

    class T(unittest.TestCase):
        def setUp(self):
            self._td = tempfile.TemporaryDirectory(prefix="gt_copy_test_")
            self.root = Path(self._td.name).resolve()
            self.layout = make_tree(self.root)

        def tearDown(self):
            self._td.cleanup()

        def test_excludes_build_output_saved_and_tokens(self):
            plan = build_plan(self.layout.source)
            paths = {r for r, _ in plan.files}
            for bad in ("Binaries/Mac/libCesium.dylib", "Intermediate/Build/x.o", "Saved/Config/cesium_ion_token.txt",
                        "Source/Nested/Saved/inner.txt", "Source/Nested/Binaries/inner.bin", "DerivedDataCache/ddc.bin",
                        "cesium_ion_token", "Config/my_ion_token.txt", ".env", "Resources/key.pem", "Resources/.DS_Store"):
                self.assertNotIn(bad, paths, bad)
            for p in paths:
                parts = [x.lower() for x in p.split("/")]
                self.assertFalse({"binaries", "intermediate", "saved", "derivedatacache", "deriveddatacache"} & set(parts), p)
            # real code with "Token" in the name is still copied
            self.assertIn("Source/CesiumEditor/Private/SelectCesiumIonToken.cpp", paths)
            self.assertIn("Source/CesiumEditor/Private/CesiumIonTokenTroubleshooting.h", paths)
            self.assertIn("CesiumForUnreal.uplugin", paths)
            self.assertEqual(len(paths), 8)

        def test_never_opens_or_lists_excluded_dirs(self):
            seen: List[str] = []
            real_scandir = os.scandir
            real_open = open

            def rec_scandir(p="."):
                seen.append(str(p))
                return real_scandir(p)

            def rec_open(p, *a, **k):
                seen.append(str(p))
                return real_open(p, *a, **k)

            with mock.patch("os.scandir", rec_scandir), mock.patch("builtins.open", rec_open):
                quiet(run, self.layout, ns(apply=True, hash=True), big_free, nodf)
            for p in seen:
                parts = [x.lower() for x in Path(p).parts]
                if "plugins" in parts and "groundtruth" in parts:
                    continue  # destination side
                src_side = str(self.layout.source) in p
                if src_side:
                    self.assertFalse({"saved", "binaries", "intermediate", "deriveddatacache"} & set(parts), p)
                    self.assertNotIn("cesium_ion_token", Path(p).name.lower(), p)

        def test_refuses_out_of_tree_destination(self):
            outside = self.root / "elsewhere" / "CesiumForUnreal"
            with self.assertRaises(Refused):
                quiet(run, self.layout, ns(apply=True, dest=str(outside)), big_free, nodf)
            self.assertFalse((self.root / "elsewhere").exists())
            for bad in (self.layout.gt_root / ".." / "Escape", self.layout.gt_root, self.layout.source,
                        self.layout.source / "Plugins", self.layout.repo_root / "Docs",
                        Path("/tmp/gt_copy_test_escape")):
                with self.assertRaises(Refused, msg=str(bad)):
                    check_dest(self.layout, bad)
            self.assertEqual(snapshot(self.layout.gt_root), ["Scripts"])

        def test_refuses_symlink_destination_escape(self):
            outside = self.root / "outside_target"
            outside.mkdir()
            link = self.layout.gt_root / "Plugins"
            link.symlink_to(outside, target_is_directory=True)
            with self.assertRaises(Refused):
                quiet(run, self.layout, ns(apply=True), big_free, nodf)
            self.assertEqual(list(outside.iterdir()), [])

        def test_refuses_manifest_outside_allowed_roots(self):
            with self.assertRaises(Refused):
                quiet(run, self.layout, ns(manifest=str(self.root / "evil.json")), big_free, nodf)
            with self.assertRaises(Refused):
                quiet(run, self.layout, ns(manifest=str(self.layout.source / "m.json")), big_free, nodf)

        def test_dry_run_writes_nothing(self):
            before = snapshot(self.root)
            quiet(run, self.layout, ns(), big_free, nodf)
            self.assertEqual(snapshot(self.root), before)

        def test_apply_copies_hashes_and_is_idempotent_without_deleting(self):
            before_paths = set(snapshot(self.root))
            src_before = {p.relative_to(self.layout.source).as_posix(): p.read_bytes()
                          for p in self.layout.source.rglob("*") if p.is_file()}
            quiet(run, self.layout, ns(apply=True), big_free, nodf)
            dest = self.layout.dest
            self.assertTrue((dest / "Source/CesiumRuntime/Private/A.cpp").is_file())
            self.assertFalse((dest / "Saved").exists())
            self.assertFalse((dest / "Binaries").exists())
            self.assertFalse((dest / "Intermediate").exists())
            self.assertFalse((dest / "cesium_ion_token").exists())
            m = json.loads(self.layout.manifest.read_text())
            self.assertEqual(m["status"], "applied")
            self.assertEqual(m["file_count"], 8)
            for e in m["files"]:
                self.assertEqual(sha256_file(dest.joinpath(*e["path"].split("/"))), e["sha256"])
            # nothing written anywhere except the two allowed roots
            new_paths = set(snapshot(self.root)) - before_paths
            for p in new_paths:
                self.assertTrue(p.startswith("repo/Unreal/GroundTruth/") or p.startswith("repo/Docs/GroundTruth/"), p)
            src_after = {p.relative_to(self.layout.source).as_posix(): p.read_bytes()
                         for p in self.layout.source.rglob("*") if p.is_file()}
            self.assertEqual(src_before, src_after)  # source tree untouched
            # extra file in destination is left alone; a changed source file is re-copied, others skipped
            extra = dest / "Extra.txt"
            extra.write_text("keep me")
            (self.layout.source / "Source/CesiumRuntime/Private/A.cpp").write_bytes(b"int a; int b;\n")
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                run(self.layout, ns(apply=True), big_free, nodf)
            self.assertIn("To copy: 1 files", buf.getvalue())
            self.assertIn("unchanged (already identical): 7", buf.getvalue())
            self.assertTrue(extra.is_file())
            self.assertEqual((dest / "Source/CesiumRuntime/Private/A.cpp").read_bytes(), b"int a; int b;\n")
            self.assertEqual(list(dest.rglob("*" + PART_SUFFIX)), [])

        def test_disk_guard_blocks_apply_and_override_allows(self):
            tiny_free = lambda p: 25 * GIB + 10  # noqa: E731 - the fixture is larger than 10 bytes, so free-after < 25 GiB
            with self.assertRaises(Refused):
                quiet(run, self.layout, ns(apply=True), tiny_free, nodf)
            self.assertFalse(self.layout.dest.exists())
            self.assertFalse(self.layout.manifest.exists())
            quiet(run, self.layout, ns(apply=True, i_accept_low_disk=True), tiny_free, nodf)
            self.assertTrue(self.layout.dest.exists())

        def test_symlinks_in_source_are_skipped_not_followed(self):
            secret = self.root / "outside_secret.txt"
            secret.write_text("TOP SECRET")
            (self.layout.source / "Resources" / "link.txt").symlink_to(secret)
            (self.layout.source / "linkdir").symlink_to(self.root, target_is_directory=True)
            plan = build_plan(self.layout.source)
            self.assertIn("Resources/link.txt", plan.skipped_symlinks)
            self.assertIn("linkdir", plan.skipped_symlinks)
            self.assertNotIn("Resources/link.txt", {r for r, _ in plan.files})

        def test_exclude_lib_platforms(self):
            plan = build_plan(self.layout.source, ["Android", "iOS", "Linux"])
            paths = {r for r, _ in plan.files}
            self.assertNotIn("Source/ThirdParty/lib/Android-aarch64-Release/libx.a", paths)
            self.assertIn("Source/ThirdParty/lib/Windows-AMD64-Release/x.lib", paths)

    suite = unittest.defaultTestLoader.loadTestsFromTestCase(T)
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    return 0 if result.wasSuccessful() else 1


# --------------------------------------------------------------------------------------------------------------------

def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                 epilog="Dry run is the default. --apply is for the orchestrator after reviewing the dry run.")
    ap.add_argument("--apply", action="store_true", help="actually copy (default: dry run)")
    ap.add_argument("--list", action="store_true", help="print every file path and size")
    ap.add_argument("--hash", action="store_true", help="dry run: also compute SHA-256 of every source file (read only)")
    ap.add_argument("--write-manifest", action="store_true", help="dry run: write the planned manifest (implies --hash)")
    ap.add_argument("--dest", help="destination folder (must be inside Unreal/GroundTruth); default Plugins/CesiumForUnreal")
    ap.add_argument("--manifest", help="manifest path (must be inside Unreal/GroundTruth or Docs/GroundTruth)")
    ap.add_argument("--exclude-lib-platforms", default="", help="comma list of lib platforms to skip, e.g. Android,iOS,Linux")
    ap.add_argument("--i-accept-low-disk", action="store_true", help="Jake only: allow free space after copy below 25 GiB")
    ap.add_argument("--no-verify", action="store_true", help="skip the post-copy SHA-256 re-read")
    ap.add_argument("--self-test", action="store_true", help="run the unit tests in temp directories and exit")
    args = ap.parse_args(argv)
    if args.self_test:
        return self_test()
    try:
        return run(real_layout(), args)
    except Refused as e:
        print(f"REFUSED: {e}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
