#!/usr/bin/env python3
"""Indexes a shader dump into one CSV: one row per shader with what its disassembly declares, so a
question like "which shaders read cAdaptLumParam?" or "all compute shaders with g_LightParam" is a
filter on one file instead of a search through thousands.

The dump folder holds the DevKit's files named <hash>.<target>.cso/.asm/.hlsl (e.g.
0xB5910EBC.ps_5_0.asm), flat or in subfolders (cso/, asm/, hlsl/). The .asm (fxc /dumpbin) is
the source of the columns; a shader without one only gets its file columns.

Columns:
  hash, type (vs/ps/cs/...), target (ps_5_0), cso / asm (1 if the file exists), hlsl (the folders
  holding a decompile, e.g. "hlsl; hlsl_v2" when two decompilers were run), instructions (fxc's "Approximately N instruction slots"),
  cbuffers (names with their slot, cb0 first), cbuffer_vars (the variables inside them),
  textures, samplers, uavs (name@slot), outputs (render targets a pixel shader writes),
  features (what decompilers tend to trip over: dynamic cbuffer index, struct cbuffer, array in a
  cbuffer, indexable temp),
  role / area / mod (from ../SHADERS.md, or the generated family: point light, material, iris, AO mask).
Lists inside a cell are separated by "; ".

Usage: python index_shaders.py <dump folder> [output.csv]
  Default output: <dump folder>/shaders_index.csv. Run it again after each new dump, before the shader
  packs are rebuilt: the packs in build/Release/renodx tell which lights and materials the mod replaced.
"""

import csv
import os
import pathlib
import re
import sys

import shader_pack

MOD_FOLDER = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RE_FILE = re.compile(r"^(0x[0-9A-Fa-f]{8})\.((vs|ps|cs|gs|hs|ds)_\d_\d)\.(cso|asm|hlsl)$")
RE_TARGET = re.compile(r"^(vs|ps|cs|gs|hs|ds)_\d_\d$")
RE_CBUFFER = re.compile(r"^// cbuffer (\w+)")
# "float4 x[2][4];// Offset:" (no space before "//" when the declaration is long), and "} m_Light;"
# for a struct member.
RE_CBUFFER_VAR = re.compile(r"^//\s+(?:[\w<>, ]+?\s+|\}\s*)(\w+)((?:\[\d+\])*);\s*// Offset:")
RE_BINDING = re.compile(r"^// (\S+)\s+(sampler|texture|cbuffer|tbuffer|UAV|structured|byteaddress|\w+)\s+\S+\s+\S+\s+(\S+)\s+(\d+)\s*$")
RE_INSTRUCTIONS = re.compile(r"^// Approximately (\d+) instruction slots used")
RE_OUTPUT = re.compile(r"^// SV_TARGET\s+(\d+)")
RE_ROW = re.compile(r"^\|\s*(0x[0-9A-Fa-f]{8})\s*\|\s*(\w+)\s*\|\s*([^|]*?)\s*\|\s*([^|]*?)\s*\|\s*([^|]*?)\s*\|")
PACK_FOLDER = pathlib.Path(MOD_FOLDER).parents[2] / "build" / "Release" / "renodx"
PACKS = {"ffxiv-point-lights.pak": (shader_pack.PAK_TYPE_POINT_LIGHTS, "point light (generated)"),
         "ffxiv-materials.pak": (shader_pack.PAK_TYPE_MATERIALS, "material (generated)")}
GENERATED = {"lighting/point_lights.hpp": "point light (generated)", "materials/irises.hpp": "iris (generated)",
             "ao/ao_masks.hpp": "AO mask (generated)"}


def normalize(shader_hash):
  return "0x" + shader_hash[2:].upper()


def known_roles():
  roles = {}
  for file_name, (pack_type, role) in PACKS.items():
    try:
      hashes = shader_pack.ReadExistingPakHashes(PACK_FOLDER / file_name, pack_type, 0xFFFFFFFF)
    except ValueError as error:
      print(f"warning: {file_name}: {error}", file=sys.stderr)
      hashes = None
    if hashes is None:
      print(f"warning: no usable {PACK_FOLDER / file_name}, its shaders get no role", file=sys.stderr)
      continue
    for shader_hash in hashes:
      roles[f"0x{shader_hash:08X}"] = {"role": role, "area": "", "mod": "replaced"}
  for file_name, role in GENERATED.items():
    path = os.path.join(MOD_FOLDER, file_name)
    if os.path.exists(path):
      with open(path, errors="replace") as file:
        text = file.read()
      for shader_hash in re.findall(r"0x[0-9A-Fa-f]{8}\b", text):
        roles[normalize(shader_hash)] = {"role": role, "area": "", "mod": "replaced"}
  path = os.path.join(MOD_FOLDER, "SHADERS.md")
  if os.path.exists(path):
    with open(path, encoding="utf-8", errors="replace") as file:
      for line in file:
        match = RE_ROW.match(line)
        if match:
          roles[normalize(match.group(1))] = {"role": match.group(4), "area": match.group(3), "mod": match.group(5)}
  return roles


def read_asm(path):
  info = {"target": "", "instructions": "", "cbuffers": [], "cbuffer_vars": [], "textures": [], "samplers": [],
          "uavs": [], "outputs": 0, "features": set()}
  section = None
  in_cbuffer = False  # Buffer Definitions also list StructuredBuffer ("Resource bind info") and tbuffer blocks
  with open(path, errors="replace") as file:
    lines = file.readlines()
  for line in lines:
    line = line.rstrip()
    if RE_TARGET.match(line):
      info["target"] = line
      continue
    if not line.startswith("//"):
      if line.startswith("dcl_constantbuffer") and "dynamicIndexed" in line:
        info["features"].add("dynamic cbuffer index")
      elif line.startswith("dcl_indexableTemp"):
        info["features"].add("indexable temp")
      continue
    if "Buffer Definitions:" in line:
      section = "buffers"
    elif "Resource Bindings:" in line:
      section = "bindings"
    elif "Input signature:" in line:
      section = "input"
    elif "Output signature:" in line:
      section = "output"
    match = RE_INSTRUCTIONS.match(line)
    if match:
      info["instructions"] = match.group(1)
    if section == "buffers":
      if RE_CBUFFER.match(line):
        in_cbuffer = True
      elif line.startswith(("// Resource bind info", "// tbuffer")):
        in_cbuffer = False
      if not in_cbuffer:
        continue
      if re.match(r"^//\s+struct\b", line):
        info["features"].add("struct cbuffer")
      match = RE_CBUFFER_VAR.match(line)
      if match:
        info["cbuffer_vars"].append(match.group(1))
        if match.group(2):
          info["features"].add("array in cbuffer")
    elif section == "bindings":
      match = RE_BINDING.match(line)
      if match and not match.group(1).startswith("-"):
        name, kind, slot = match.group(1), match.group(2), match.group(3)
        entry = f"{name}@{slot}"
        if kind == "cbuffer":
          info["cbuffers"].append(entry)
        elif kind == "sampler":
          info["samplers"].append(entry)
        elif slot.startswith("u"):
          info["uavs"].append(entry)
        elif slot.startswith("t"):
          info["textures"].append(entry)
    elif section == "output" and RE_OUTPUT.match(line):
      info["outputs"] += 1
  return info


def main():
  if len(sys.argv) < 2:
    print(__doc__)
    sys.exit(1)
  dump = sys.argv[1]
  output = sys.argv[2] if len(sys.argv) > 2 else os.path.join(dump, "shaders_index.csv")

  shaders = {}
  for folder, _, files in os.walk(dump):
    for file_name in files:
      match = RE_FILE.match(file_name)
      if not match:
        continue
      shader_hash = normalize(match.group(1))
      shader = shaders.setdefault(shader_hash, {"hash": shader_hash, "type": match.group(3),
                                                "target": match.group(2), "cso": 0, "asm": 0, "hlsl": 0})
      if match.group(4) == "hlsl":
        shader.setdefault("hlsl_folders", set()).add(os.path.relpath(folder, dump).replace("\\", "/"))
      else:
        shader[match.group(4)] = 1
      if match.group(4) == "asm":
        shader["asm_path"] = os.path.join(folder, file_name)

  roles = known_roles()
  columns = ["hash", "type", "target", "cso", "asm", "hlsl", "instructions", "cbuffers", "cbuffer_vars", "textures",
             "samplers", "uavs", "outputs", "features", "role", "area", "mod"]
  with open(output, "w", newline="", encoding="utf-8") as file:
    writer = csv.DictWriter(file, fieldnames=columns, extrasaction="ignore")
    writer.writeheader()
    for shader_hash in sorted(shaders):
      shader = shaders[shader_hash]
      if "asm_path" in shader:
        info = read_asm(shader["asm_path"])
        shader["target"] = info["target"] or shader["target"]
        shader["instructions"] = info["instructions"]
        shader["outputs"] = info["outputs"] if shader["type"] == "ps" else ""
        for key in ("cbuffers", "cbuffer_vars", "textures", "samplers", "uavs"):
          shader[key] = "; ".join(info[key])
        shader["features"] = "; ".join(sorted(info["features"]))
      shader["hlsl"] = "; ".join(sorted(shader.get("hlsl_folders", ())))
      shader.update(roles.get(shader_hash, {}))
      writer.writerow(shader)

  types = {}
  for shader in shaders.values():
    types[shader["type"]] = types.get(shader["type"], 0) + 1
  print(f"{len(shaders)} shaders ({', '.join(f'{count} {kind}' for kind, count in sorted(types.items()))}), "
        f"{sum(1 for shader in shaders.values() if shader['asm'])} with .asm, "
        f"{sum(1 for shader_hash in shaders if shader_hash in roles)} known -> {output}")
  # Decompiles per folder (two decompilers side by side: which one manages more, and where).
  folders = sorted({folder for shader in shaders.values() for folder in shader.get("hlsl_folders", ())})
  for folder in folders:
    count = sum(1 for shader in shaders.values() if folder in shader.get("hlsl_folders", ()))
    print(f"  {folder}: {count} decompiled")
  if len(folders) > 1:
    for folder in folders:
      only = sorted(shader_hash for shader_hash, shader in shaders.items()
                    if shader.get("hlsl_folders") == {folder})
      if only:
        print(f"  only in {folder}: {len(only)} ({', '.join(only[:10])}{' ...' if len(only) > 10 else ''})")
  failed = [shader for shader in shaders.values() if not shader.get("hlsl_folders")]
  print(f"  no decompile at all: {len(failed)}")
  if failed and folders:
    for feature in ("dynamic cbuffer index", "struct cbuffer", "array in cbuffer", "indexable temp"):
      with_feature = [shader for shader in shaders.values() if feature in shader.get("features", "")]
      if with_feature:
        failed_with = sum(1 for shader in with_feature if not shader.get("hlsl_folders"))
        print(f"    {feature}: {failed_with} of {len(with_feature)} failed")
  # Shaders the mod hooks that this dump lacks (after a patch: renamed hashes). The generated
  # families only as a count; compare_hashes.py lists them.
  missing = sorted(shader_hash for shader_hash, role in roles.items()
                   if role["mod"] != "known" and shader_hash not in shaders and "generated" not in role["role"])
  missing_generated = sum(1 for shader_hash, role in roles.items()
                          if "generated" in role["role"] and shader_hash not in shaders)
  if missing or missing_generated:
    print(f"Hooked by the mod but not in this dump: {', '.join(missing) or 'none'}"
          f" (+ {missing_generated} generated)")


if __name__ == "__main__":
  main()
