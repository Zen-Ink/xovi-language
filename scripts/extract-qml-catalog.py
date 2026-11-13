#!/usr/bin/env python3
"""Extract a Qt translation catalog from an exported firmware resource tree."""
import argparse
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("resource_dir", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("--lupdate", default="lupdate")
args = parser.parse_args()
root = args.resource_dir.resolve(strict=True)
if not root.is_dir():
    parser.error("resource_dir must be an exported resource directory")
files = sorted(root.rglob("*.qml"))
if not files:
    parser.error("resource_dir contains no QML files")
output = args.output.resolve()
if output.is_relative_to(root):
    parser.error("output must be outside the resource tree")
output.parent.mkdir(parents=True, exist_ok=True)
print(f"Extracting {len(files)} QML files from {root}", flush=True)
subprocess.run([args.lupdate, "-recursive", str(root), "-no-obsolete", "-ts", str(output)], check=True)
