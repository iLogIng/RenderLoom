#!/usr/bin/env python3
"""Verify renderer bundle hashes against both manifests."""

from __future__ import annotations

import argparse
import hashlib
import json
import pathlib
import sys


def sha256(path: pathlib.Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--dist", default="js/dist")
    parser.add_argument("--golden", default="tests/golden")
    args = parser.parse_args()

    dist_dir = pathlib.Path(args.dist)
    golden_dir = pathlib.Path(args.golden)
    golden_path = golden_dir / "manifest.json"
    dist_manifest_path = dist_dir / "manifest.json"

    errors: list[str] = []
    try:
        dist_manifest = json.loads(dist_manifest_path.read_text())
        golden_manifest = json.loads(golden_path.read_text())
    except (OSError, json.JSONDecodeError) as error:
        print(f"cannot read manifests: {error}", file=sys.stderr)
        return 1

    dist_bundles = dist_manifest.get("bundles", {})
    if not dist_bundles:
        errors.append("dist manifest has no bundles")

    for name, entry in sorted(dist_bundles.items()):
        path = dist_dir / name
        if not path.is_file():
            errors.append(f"missing bundle: {path}")
            continue
        actual_size = path.stat().st_size
        actual_sha = sha256(path)
        if entry.get("size") != actual_size:
            errors.append(f"{name}: size {actual_size} != {entry.get('size')}")
        if entry.get("sha256") != actual_sha:
            errors.append(f"{name}: sha256 mismatch")

    for name, expected in sorted(golden_manifest.get("bundles", {}).items()):
        filename = expected.get("file")
        actual = dist_bundles.get(filename)
        if actual is None:
            errors.append(f"golden bundle {name} has no dist entry ({filename})")
            continue
        for field in ("sha256", "size"):
            if expected.get(field) != actual.get(field):
                errors.append(f"golden bundle {name}: {field} does not match dist")

    golden_entries = golden_manifest.get("goldens", {})
    known_goldens: set[tuple[str, str]] = set()
    for kind, entries in sorted(golden_entries.items()):
        for name, expected in sorted(entries.items()):
            known_goldens.add((kind, name))
            path = golden_dir / kind / name
            if not path.is_file():
                errors.append(f"missing golden: {path}")
                continue
            raw = path.read_bytes()
            if expected.get("size") != len(raw):
                errors.append(f"{path}: size does not match manifest")
            if expected.get("sha256") != hashlib.sha256(raw).hexdigest():
                errors.append(f"{path}: sha256 does not match manifest")

    for kind_dir in sorted(golden_dir.iterdir()):
        if not kind_dir.is_dir():
            continue
        for path in sorted(kind_dir.glob("*.svg")):
            if (kind_dir.name, path.name) not in known_goldens:
                errors.append(f"unlisted golden: {path}")

    if errors:
        for error in errors:
            print(f"bundle verification failed: {error}", file=sys.stderr)
        return 1

    print(f"verified {len(dist_bundles)} bundles against dist and golden manifests")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
