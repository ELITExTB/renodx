#!/usr/bin/env python3
"""Checks which shaders the mod hooks still exist in a shader dump and in DevKit traces.

For game patches and other builds of the game (e.g. a new benchmark): every hash the mod uses is
looked up in the dump (by file name, 0x????????.*.asm / .hlsl / .cso) and counted in each trace
(bind_pipeline lines of a reshade.log written by the DevKit's Trace).

Hashes come from the mod's shader file names (all subfolders, e.g. lighting/point_lights/) and from the
hash literals in its C++ code (`{0x...`, `(0x...`, `crc32 = 0x...`, `== 0x...`, comments ignored), and
from the shader packs in build/Release/renodx (run it before rebuilding them; not with --mod).
The label is the file name prefix or the comment at the end of the code line.

Usage: python compare_hashes.py <dump folder> [trace.log ...] [--mod <mod folder>] [--all]
  <dump folder>  folder (searched recursively) with the dumped shaders
  trace.log      optional reshade.log files with a DevKit trace
  --mod          mod folder (default: the folder above this script)
  --all          list every hash; default: the named shaders (not the generated light wrappers and
                 the packs) one per line, the others only as a count per family
"""

import argparse
import pathlib
import re
import sys

import shader_pack

HASH = re.compile(r"0x[0-9A-Fa-f]{8}")
CODE_HASH = re.compile(r"(?:[{(]\s*|crc32\s*=\s*|==\s*)(0x[0-9A-Fa-f]{8})u?\b")
TRACE_HASH = re.compile(r"(?:vertex|pixel|compute|geometry|hull|domain)_shader: (0x[0-9a-f]{8})")
GENERATED_FOLDERS = {"point_lights"}


def normalize(value):
  return "0x" + value[2:].upper()


def strip_comments(code):
  code = re.sub(r"/\*.*?\*/", "", code, flags=re.S)
  return re.sub(r"//[^\n]*", "", code)


def mod_hashes(mod):
  """hash -> (label, generated family or "")"""
  hashes = {}
  for path in mod.rglob("*.hlsl"):
    match = HASH.search(path.name)
    if not match:
      continue
    label = path.name[:match.start()].rstrip("_") or path.parent.name
    generated = any(part in GENERATED_FOLDERS for part in path.relative_to(mod).parts[:-1])
    hashes.setdefault(normalize(match.group(0)), (label, "light wrapper" if generated else ""))
  for path in list(mod.rglob("*.cpp")) + list(mod.rglob("*.hpp")):
    lines = path.read_text(errors="replace").splitlines()
    for index, line in enumerate(lines):
      for match in CODE_HASH.finditer(strip_comments(line)):
        value = normalize(match.group(1))
        if value not in hashes:
          hashes[value] = (code_label(lines, index) or path.name,
                           "light wrapper" if path.name == "point_lights.hpp" else "")
  if mod.resolve() == shader_pack.GAME_DIR:
    for family, pack_hashes in shader_pack.InstalledPackHashes().items():
      for value in pack_hashes:
        hashes.setdefault(value, (f"{family} pack", f"{family} pack"))
  return hashes


def code_label(lines, index):
  """The comment of a shader table entry: at the end of its line or of the entry's last line
  (`}},  // ...`, a few lines further), else the comment line above it."""
  for line in lines[index:index + 8]:
    if "//" in line and line.strip()[:2] != "//":
      return line.split("//", 1)[1].strip()
    if line.rstrip().endswith(("},", "}},")):
      break
  for line in reversed(lines[max(0, index - 10):index]):
    if line.strip().startswith("//"):
      return line.strip(" /")
  return ""


def dump_hashes(folder):
  found = set()
  for path in folder.rglob("*"):
    if path.suffix.lower() in (".asm", ".hlsl", ".cso"):
      match = HASH.match(path.name)
      if match:
        found.add(normalize(match.group(0)))
  return found


def trace_counts(path):
  counts = {}
  for line in path.open(errors="replace"):
    if "bind_pipeline" not in line:
      continue
    for match in TRACE_HASH.finditer(line):
      value = normalize(match.group(1))
      counts[value] = counts.get(value, 0) + 1
  return counts


def main(argv):
  parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
  parser.add_argument("dump", type=pathlib.Path)
  parser.add_argument("traces", type=pathlib.Path, nargs="*")
  parser.add_argument("--mod", type=pathlib.Path, default=pathlib.Path(__file__).resolve().parent.parent)
  parser.add_argument("--all", action="store_true")
  args = parser.parse_args(argv)
  mod = args.mod
  show_all = args.all
  dump = dump_hashes(args.dump)
  traces = [(path.name, trace_counts(path)) for path in args.traces]
  hashes = mod_hashes(mod)
  print(f"mod: {mod}  ({len(hashes)} hashes)  dump: {len(dump)} shaders")

  # Trace columns: pipeline binds with the shader (a draw can bind it for several stages).
  header = f"{'hash':<11} {'dump':<5}" + "".join(f" {name[:14]:>14}" for name, _ in traces) + "  label"
  print(header)
  families = {}  # generated family -> [in the dump, total]
  for value, (label, generated) in sorted(hashes.items(), key=lambda item: (item[1][1], item[1][0], item[0])):
    in_dump = value in dump
    if generated and not show_all:
      counts = families.setdefault(generated, [0, 0])
      counts[0] += in_dump
      counts[1] += 1
      continue
    counts = "".join(f" {counts.get(value, 0):>14}" for _, counts in traces)
    print(f"{value:<11} {'yes' if in_dump else 'NO':<5}{counts}  {label}")
  for family, (found, total) in families.items():
    print(f"generated, {family}: {found} of {total} in the dump (--all lists them)")

  named = [value for value, (_, generated) in hashes.items() if not generated]
  print(f"named shaders missing in the dump: {sum(value not in dump for value in named)} of {len(named)}")
  return 0


if __name__ == "__main__":
  sys.exit(main(sys.argv[1:]))
