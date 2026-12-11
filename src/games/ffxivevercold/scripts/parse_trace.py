#!/usr/bin/env python3
"""Turns a RenoDX DevKit trace (reshade.log) into one compact line per draw, dispatch, copy and
clear, one file per traced frame. Much easier to read and grep than the raw log.

Line format (resource handles shortened to their last 6 hex digits):
  <index> draw(...)     vs=<hash> ps=<hash> rt=<render targets> ds=<depth> vp=<w>x<h>@<x>,<y> t=<slot>:<srv>,...
  <index> dispatch(...) cs=<hash> u=<slot>:<uav>,... t=<slot>:<srv>,...
  <index> copy ... / clear ... / present
t= lists the pixel shader SRVs for draws and the compute SRVs for dispatches. The state is the
one the game set; the mod's own passes and pushes don't show up in a trace.

Usage: python parse_trace.py <reshade.log> <output folder>
  Writes <output folder>/frame<N>.txt and prints the number of lines per frame.
  Typical use: grep the frames for a hash (lower case, e.g. 0x85e777ef) and read the lines
  around it to see what the pass reads and writes.
"""

import os
import re
import sys

RE_PIPELINE = re.compile(r"bind_pipeline\(0x[0-9a-f]+, layout: 0x[0-9a-f]+, (.*)\)$")
RE_SHADER = re.compile(r"(vertex_shader|pixel_shader|compute_shader): (0x[0-9a-f]+)")
RE_RENDER_TARGET = re.compile(r"on_bind_render_targets\((0x[0-9a-f]+)(?:, res: (0x[0-9a-f]+))?.*\)\[(\d+)\]")
RE_DEPTH = re.compile(r"on_bind_depth_stencil\((.*)\)")
RE_VIEWPORT = re.compile(r"OnBindViewports\(([^,]+), ([^,]+), ([^,]+), ([^,]+),")
RE_PUSH = re.compile(r"push_descriptors\(0x[0-9a-f]+\[(\d)\]\[(\d+)\], type: (\w+), stages: (\w+) \(\w+\), (.*)\)\[")
RE_RESOURCE = re.compile(r"res:\s*(0x[0-9a-f]+)")
STAGE_KEYS = {"vertex_shader": "vs", "pixel_shader": "ps", "compute_shader": "cs"}


def short(handle):
  return handle[-6:] if handle and handle.startswith("0x") else handle


def views(bound):
  return ",".join(f"{slot}:{short(handle)}" for slot, handle in sorted(bound.items()) if handle)


def snapshot(state, kind, args):
  if kind == "dispatch":
    srvs = {slot: handle for (stage, slot), handle in state["srv"].items() if stage == "compute"}
    return f"dispatch({args}) cs={state['cs']} u={views(state['uav'])} t={views(srvs)}"
  srvs = {slot: handle for (stage, slot), handle in state["srv"].items() if stage == "pixel"}
  targets = ",".join(short(state["rt"][i]) for i in sorted(state["rt"]) if state["rt"][i])
  return (f"{kind}({args}) vs={state['vs']} ps={state['ps']} rt={targets} ds={short(state['ds'])} "
          f"vp={state['vp']} t={views(srvs)}")


def parse(path):
  frames = []
  frame = None
  state = {"vs": "-", "ps": "-", "cs": "-", "rt": {}, "ds": "-", "vp": "-", "srv": {}, "uav": {}}
  for line in open(path, errors="replace"):
    if "[RenoDX DevKit] " not in line:
      continue
    body = line.split("[RenoDX DevKit] ", 1)[1].rstrip()
    if body.startswith("--- Frame"):
      frame = []
      frames.append(frame)
      continue
    if frame is None:
      continue
    if match := RE_PIPELINE.search(body):
      for stage, value in RE_SHADER.findall(match.group(1)):
        state[STAGE_KEYS[stage]] = value
    elif match := RE_RENDER_TARGET.search(body):
      if match.group(3) == "0":
        state["rt"] = {}
      state["rt"][int(match.group(3))] = match.group(2)
    elif match := RE_DEPTH.search(body):
      state["ds"] = match.group(1)
    elif match := RE_VIEWPORT.search(body):
      x, y, width, height = (float(value) for value in match.groups())
      state["vp"] = f"{width:.0f}x{height:.0f}@{x:.0f},{y:.0f}"
    elif match := RE_PUSH.search(body):
      _, slot, kind, stage, rest = match.groups()
      resource = RE_RESOURCE.search(rest)
      handle = resource.group(1) if resource else None
      if kind == "texture_shader_resource_view":
        state["srv"][(stage, int(slot))] = handle
      elif kind == "texture_unordered_access_view":
        state["uav"][int(slot)] = handle
    elif body.startswith("on_draw_indexed("):
      frame.append(snapshot(state, "drawi", body[len("on_draw_indexed("):-1]))
    elif body.startswith("on_draw("):
      frame.append(snapshot(state, "draw", body[len("on_draw("):-1]))
    elif body.startswith("on_dispatch("):
      frame.append(snapshot(state, "dispatch", body[len("on_dispatch("):-1]))
    elif body.startswith("on_draw_or_dispatch_indirect("):
      args = body[len("on_draw_or_dispatch_indirect("):-1]
      frame.append(snapshot(state, "dispatch" if args.startswith("dispatch") else "draw", "indirect " + args))
    elif body.startswith(("OnCopyTextureRegion", "on_copy_resource")):
      frame.append("copy " + body)
    elif body.startswith(("OnClearRenderTargetView", "OnClearDepthStencilView")):
      frame.append("clear " + body)
    elif body.startswith("present"):
      frame.append("present")
  return frames


def main(argv):
  if len(argv) != 2:
    print(__doc__)
    return 1
  frames = parse(argv[0])
  os.makedirs(argv[1], exist_ok=True)
  for number, frame in enumerate(frames):
    with open(os.path.join(argv[1], f"frame{number}.txt"), "w") as out:
      for index, line in enumerate(frame):
        out.write(f"{index:5d} {line}\n")
  print(f"{len(frames)} frames, lines per frame: {[len(frame) for frame in frames]}")
  return 0


if __name__ == "__main__":
  sys.exit(main(sys.argv[1:]))
