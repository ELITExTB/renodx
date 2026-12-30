#!/usr/bin/env python3
"""Translates fxc disassembly (ps_5_0, D3DDisassemble text) into compilable HLSL.

For the game shaders 3Dmigoto could not decompile. The output mimics the declarations of a 3Dmigoto
decompile (cbuffer structs and resource names from the reflection header, "g_Foo.T" -> "g_Foo_T",
"g_Foo.S" -> "g_Foo_S_s"), so generate_point_lights.py can wrap it like the decompiled lights.

Translation model: every temp, input and output register is a float4 holding raw 32 bit values.
Integer instructions read them with asint/asuint and write with asfloat, so integer values and
masks keep their exact bits. Constant buffers are read through their struct members (exact layout
from the reflection offsets); a dynamically indexed constant buffer is declared as a raw float4
array instead. Literals of the disassembly have 6 decimals, the same as the text the game's
shaders were dumped as.

Usage: python asm_to_hlsl.py <asm folder> <output folder> [filter substring]
  Translates every 0x????????.ps_5_0.asm (only files containing the filter, if given) into
  0x????????.ps_5_0.hlsl. Prints the files it could not translate.
"""

import math
import pathlib
import re
import struct
import sys

COMPONENTS = "xyzw"

# D3D10/11 SM4/SM5 bytecode token constants (d3d11TokenizedProgramFormat.hpp).
OPCODE_CUSTOMDATA = 0x35
CUSTOMDATA_DCL_IMMEDIATE_CONSTANT_BUFFER = 3
OPERAND_TYPE_IMMEDIATE32 = 4
OPERAND_TYPE_IMMEDIATE64 = 5


def ExtractDxbcLiterals(cso_bytes):
  """Extracts exact 32-bit ICB rows and instruction immediate32 tuples from a DXBC SHEX/SHDR chunk.

  D3DDisassemble formats float literals with %.6f, which rounds small epsilons like 1e-8 (used in
  GGX specular denominators) to 0.000000 and causes 0/0 NaNs. Reading the raw 32-bit words directly
  from the sibling .cso keeps every constant bit-exact.
  """
  if len(cso_bytes) < 32:
    raise TranslateError("DXBC buffer smaller than header")
  magic, _, _, total_size, chunk_count = struct.unpack_from("<4s16sIII", cso_bytes, 0)
  if magic != b"DXBC":
    raise TranslateError("invalid DXBC header")
  if total_size < 32 or total_size > len(cso_bytes):
    raise TranslateError("invalid DXBC total size")
  if 32 + chunk_count * 4 > total_size:
    raise TranslateError("DXBC chunk table out of bounds")
  offsets = struct.unpack_from(f"<{chunk_count}I", cso_bytes, 32)
  shex = None
  for off in offsets:
    if off + 8 > total_size:
      raise TranslateError("DXBC chunk header out of bounds")
    fourcc, sz = struct.unpack_from("<4sI", cso_bytes, off)
    if off + 8 + sz > total_size:
      raise TranslateError("DXBC chunk payload out of bounds")
    if fourcc in (b"SHEX", b"SHDR"):
      if sz < 8 or (sz % 4) != 0:
        raise TranslateError("invalid SHEX/SHDR chunk size")
      shex = cso_bytes[off + 8 : off + 8 + sz]
      break
  if shex is None:
    raise TranslateError("no SHEX/SHDR chunk in DXBC")

  dwords = struct.unpack_from(f"<{len(shex) // 4}I", shex, 0)
  n = dwords[1]
  if n < 2 or n > len(dwords):
    raise TranslateError("invalid SHEX/SHDR program length")
  pos = 2
  icb_rows, imm_list = [], []

  def ParseOperand(cur, end):
    if cur >= end:
      raise TranslateError("DXBC operand past instruction end")
    op_tok = dwords[cur]
    cur += 1
    num_comp = op_tok & 0x3
    op_type = (op_tok >> 12) & 0xFF
    index_dim = (op_tok >> 20) & 0x3
    extended = (op_tok >> 31) & 1
    while extended:
      if cur >= end:
        raise TranslateError("DXBC extended operand token past instruction end")
      extended = (dwords[cur] >> 31) & 1
      cur += 1
    if op_type == OPERAND_TYPE_IMMEDIATE32:
      if num_comp == 1:
        cnt = 1
      elif num_comp == 2:
        cnt = 4
      else:
        raise TranslateError(f"unsupported DXBC immediate32 component count {num_comp}")
      if cur + cnt > end:
        raise TranslateError("DXBC immediate32 past instruction end")
      imm_list.append(tuple(dwords[cur : cur + cnt]))
      return cur + cnt
    if op_type == OPERAND_TYPE_IMMEDIATE64:
      if num_comp == 1:
        cnt = 2
      elif num_comp == 2:
        cnt = 8
      else:
        raise TranslateError(f"unsupported DXBC immediate64 component count {num_comp}")
      if cur + cnt > end:
        raise TranslateError("DXBC immediate64 past instruction end")
      return cur + cnt
    for d in range(index_dim):
      rep = (op_tok >> (22 + d * 3)) & 0x7
      if rep == 0:
        cur += 1
      elif rep == 1:
        cur += 2
      elif rep == 2:
        cur = ParseOperand(cur, end)
      elif rep == 3:
        cur = ParseOperand(cur + 1, end)
      elif rep == 4:
        cur = ParseOperand(cur + 2, end)
      else:
        raise TranslateError(f"unknown DXBC index representation {rep}")
      if cur > end:
        raise TranslateError("DXBC index past instruction end")
    return cur

  while pos < n:
    tok = dwords[pos]
    opcode = tok & 0x7FF
    if opcode == OPCODE_CUSTOMDATA:
      if pos + 2 > n:
        raise TranslateError(f"truncated DXBC CUSTOMDATA at dword {pos}")
      custom_class = (tok >> 11) & 0x1FFFFF
      length = dwords[pos + 1]
      if length < 2 or pos + length > n:
        raise TranslateError(f"invalid DXBC CUSTOMDATA length {length} at dword {pos}")
      if custom_class == CUSTOMDATA_DCL_IMMEDIATE_CONSTANT_BUFFER:
        data_len = length - 2
        if (data_len % 4) != 0:
          raise TranslateError(f"truncated DXBC ICB block ({data_len} dwords)")
        data = dwords[pos + 2 : pos + length]
        for i in range(0, data_len, 4):
          icb_rows.append(list(data[i : i + 4]))
      pos += length
      continue
    length = (tok >> 24) & 0x7F
    if length == 0 or pos + length > n:
      raise TranslateError(f"invalid DXBC opcode length {length} at dword {pos}")
    end = pos + length
    # Actual SM4/SM5 declaration ranges (D3D12TokenizedProgramFormat.hpp):
    #   0x58..0x6A: DCL_RESOURCE .. DCL_GLOBAL_FLAGS
    #   0x8F..0xA2: DCL_STREAM .. DCL_RESOURCE_STRUCTURED
    if (0x58 <= opcode <= 0x6A) or (0x8F <= opcode <= 0xA2):
      pos = end
      continue
    cur = pos + 1
    ext = (tok >> 31) & 1
    while ext:
      if cur >= end:
        raise TranslateError(f"DXBC extended opcode token past instruction end at dword {pos}")
      ext = (dwords[cur] >> 31) & 1
      cur += 1
    while cur < end:
      cur = ParseOperand(cur, end)
    if cur != end:
      raise TranslateError(f"DXBC operand parse mismatch at dword {pos} (opcode 0x{opcode:x})")
    pos = end
  return icb_rows, imm_list


def ExactWordMatchesAsmLiteral(lit, exact_word):
  """Verifies an exact DXBC 32-bit word is consistent with the D3DDisassemble text literal."""
  if not lit.is_float:
    return lit.bits == exact_word
  exact_val = struct.unpack("<f", struct.pack("<I", exact_word))[0]
  asm_val = struct.unpack("<f", struct.pack("<I", lit.bits))[0]
  if not math.isfinite(exact_val) or not math.isfinite(asm_val):
    return lit.bits == exact_word
  # D3DDisassemble prints floats with %.6f (or %g/%e for large magnitudes); allow 1.5e-6 absolute
  # or 1.5e-5 relative tolerance so genuine rounding passes while swapped constants fail loudly.
  tol = max(1.5e-6, abs(exact_val) * 1.5e-5)
  return abs(exact_val - asm_val) <= tol


class TranslateError(Exception):
  pass


# ---------------------------------------------------------------------------------------------
# Reflection header


def Round16(value: int) -> int:
  return (value + 15) // 16 * 16


class Member:
  """A struct member / cbuffer variable from the reflection header."""

  def __init__(self, type_name, name, count, offset, children=None, struct_name=None, row_major=False,
               size=None):
    self.type_name = type_name  # "float3", "row_major float3x4" without prefix, "struct"
    self.name = name
    self.count = count  # array length, 0 = no array
    self.offset = offset  # absolute byte offset in the cbuffer/struct (as printed by fxc)
    self.children = children or []
    self.struct_name = struct_name
    self.row_major = row_major
    self.size = size  # only known for structs (from "Size:")

  def BaseAndShape(self):
    match = re.fullmatch(r"(float|int|uint|bool|dword)(\d)?(?:x(\d))?", self.type_name)
    if not match:
      raise TranslateError(f"unknown type {self.type_name}")
    base = {"dword": "uint", "bool": "uint"}.get(match.group(1), match.group(1))
    rows = int(match.group(2) or 1)
    cols = int(match.group(3) or 0)
    return base, rows, cols  # cols == 0: scalar/vector with "rows" components


def ParseMembers(lines, index, end_token):
  """Parses member declarations until a line starting with end_token ("}" of the struct)."""
  members = []
  while index < len(lines):
    line = lines[index].strip()
    if line.startswith(end_token):
      return members, index
    if not line or line == "{":
      index += 1
      continue
    struct_match = re.fullmatch(r"struct(?:\s+(\w+))?", line)
    if struct_match:
      children, index = ParseMembers(lines, index + 2, "}")
      tail = lines[index].strip()  # } name[N];  // Offset: X [Size: Y]
      match = re.match(r"\}\s*([\w$]+)(?:\[(\d+)\])?;\s*//\s*Offset:\s*(\d+)(?:\s+Size:\s*(\d+))?", tail)
      if not match:
        raise TranslateError(f"struct end: {tail}")
      members.append(Member("struct", match.group(1), int(match.group(2) or 0), int(match.group(3)), children,
                            struct_match.group(1), size=int(match.group(4)) if match.group(4) else None))
      index += 1
      continue
    match = re.match(r"(row_major\s+|column_major\s+)?(\w+)\s+(\w+)(?:\[(\d+)\])?;\s*//\s*Offset:\s*(\d+)", line)
    if not match:
      raise TranslateError(f"member: {line}")
    members.append(Member(match.group(2), match.group(3), int(match.group(4) or 0), int(match.group(5)),
                          row_major=(match.group(1) or "").strip() == "row_major"))
    index += 1
  raise TranslateError("unterminated struct")


def StructSize(children, packed, base_offset=0):
  """Size of a struct body: the end of its last member (fxc prints absolute cbuffer offsets)."""
  end = 0
  for member in children:
    end = max(end, (member.offset - base_offset) + MemberSize(member, packed))
  return end


def ElementSize(member, packed):
  if member.type_name == "struct":
    return member.size if member.size and not member.count else StructSize(member.children, packed, member.offset)
  base, rows, cols = member.BaseAndShape()
  if cols == 0:
    return rows * 4
  if packed:
    return rows * cols * 4
  # cbuffer matrix: row_major RxC uses R registers of which the last holds C values
  major, minor = (rows, cols) if member.row_major else (cols, rows)
  return (major - 1) * 16 + minor * 4


def ElementStride(member, packed):
  size = ElementSize(member, packed)
  return size if packed else Round16(size)


def MemberSize(member, packed):
  if member.count:
    return ElementStride(member, packed) * (member.count - 1) + ElementSize(member, packed)
  return ElementSize(member, packed)


def BuildLeaves(members, base_offset, prefix, packed, leaves, parent_offset=0):
  """dword index -> (path, accessor, base type). accessor: "" scalar, "x" vector, "_m01" matrix."""
  for member in members:
    count = member.count or 1
    stride = ElementStride(member, packed)
    rel_offset = member.offset - parent_offset
    for element in range(count):
      offset = base_offset + rel_offset + element * stride
      path = prefix + member.name + (f"[{element}]" if member.count else "")
      if member.type_name == "struct":
        BuildLeaves(member.children, offset, path + ".", packed, leaves, member.offset)
        continue
      base, rows, cols = member.BaseAndShape()
      if cols == 0:
        for i in range(rows):
          leaves[offset // 4 + i] = (path, COMPONENTS[i] if rows > 1 else "", base)
        continue
      for r in range(rows):
        for c in range(cols):
          if packed:
            dword = offset // 4 + r * cols + c
          elif member.row_major:
            dword = offset // 4 + r * 4 + c
          else:
            dword = offset // 4 + c * 4 + r
          leaves[dword] = (path, f"_m{r}{c}", base)


def DeclareMembers(members, indent):
  out = []
  for member in members:
    array = f"[{member.count}]" if member.count else ""
    if member.type_name == "struct":
      out.append(f"{indent}struct\n{indent}{{\n" + "".join(DeclareMembers(member.children, indent + "  "))
                 + f"{indent}}} {member.name}{array};\n")
    else:
      major = "row_major " if member.row_major else ""
      out.append(f"{indent}{major}{member.type_name} {member.name}{array};\n")
  return out


class Reflection:

  def __init__(self, header_lines):
    self.cbuffers = {}  # name -> Member list (top level variables)
    self.structured = {}  # name -> struct Member ($Element)
    self.bindings = []  # (name, type, format, dim, bind)
    self.inputs = []  # (name, index, register)
    self.outputs = []
    lines = [line[2:] if line.startswith("//") else line for line in header_lines]
    index = 0
    while index < len(lines):
      line = lines[index].strip()
      match = re.fullmatch(r"cbuffer (\w+)", line)
      if match:
        members, index = ParseMembers(lines, index + 2, "}")
        self.cbuffers[match.group(1)] = members
        index += 1
        continue
      match = re.fullmatch(r"Resource bind info for (\w+)", line)
      if match:
        members, index = ParseMembers(lines, index + 2, "}")
        self.structured[match.group(1)] = members[0]
        index += 1
        continue
      if line.startswith("Resource Bindings:"):
        index += 4
        while index < len(lines) and lines[index].strip():
          parts = lines[index].split()
          self.bindings.append((parts[0], parts[1], parts[2], parts[3], parts[4]))
          index += 1
        continue
      if line.startswith("Input signature:") or line.startswith("Output signature:"):
        target = self.inputs if line.startswith("Input") else self.outputs
        index += 4
        while index < len(lines) and lines[index].strip():
          parts = lines[index].split()
          target.append((parts[0], int(parts[1]), int(parts[3])))
          index += 1
        continue
      index += 1


# ---------------------------------------------------------------------------------------------
# Operands


def SplitTop(text, separator=","):
  parts, depth, current = [], 0, ""
  for char in text:
    if char in "([":
      depth += 1
    elif char in ")]":
      depth -= 1
    if char == separator and depth == 0:
      parts.append(current.strip())
      current = ""
    else:
      current += char
  if current.strip():
    parts.append(current.strip())
  return parts


class Literal:

  def __init__(self, text):
    text = text.strip()
    self.text = text
    if text.startswith("0x"):
      self.bits = int(text, 16) & 0xFFFFFFFF
      self.is_float = False
    elif re.fullmatch(r"-?\d+", text):
      self.bits = int(text) & 0xFFFFFFFF
      self.is_float = False
    else:
      value = {"1.#INF00": math.inf, "-1.#INF00": -math.inf}.get(text)
      if value is None:
        if "#" in text:
          raise TranslateError(f"literal {text}")
        value = float(text)
      self.bits = struct.unpack("<I", struct.pack("<f", value))[0]
      self.is_float = True

  def Float(self):
    value = struct.unpack("<f", struct.pack("<I", self.bits))[0]
    if not self.is_float or not math.isfinite(value) or (value != 0 and abs(value) < 1.2e-38):
      return f"asfloat(0x{self.bits:08x})"
    text = repr(float(f"{value:.9g}"))
    return text

  def Int(self):
    if self.bits >= 0x80000000:
      return f"(int)0x{self.bits:08x}"
    return str(self.bits)

  def Uint(self):
    return f"0x{self.bits:08x}u" if self.bits > 0xFFFF else f"{self.bits}u"


class Operand:

  def __init__(self, text):
    text = text.strip()
    self.negate = False
    self.absolute = False
    if text.startswith("-"):
      self.negate = True
      text = text[1:].strip()
    if text.startswith("|") and text.endswith("|"):
      self.absolute = True
      text = text[1:-1].strip()
    self.literals = None
    self.swizzle = "xyzw"
    self.kind = None
    self.number = None
    self.index = None  # (register expression or None, constant)
    if text == "null":
      self.kind = "null"
      return
    if text.startswith("l("):
      self.kind = "literal"
      self.literals = [Literal(part) for part in SplitTop(text[2:-1])]
      self.swizzle = "xyzw"[:len(self.literals)] if len(self.literals) > 1 else "xxxx"
      return
    match = re.fullmatch(r"(icb|cb\d+)\[([^\]]+)\](?:\.([xyzw]+))?", text)
    if match:
      self.kind = "icb" if match.group(1) == "icb" else "cb"
      self.number = None if self.kind == "icb" else int(match.group(1)[2:])
      inner = match.group(2).replace(" ", "")
      index_match = re.fullmatch(r"(r\d+\.[xyzw])\+(-?\d+)", inner)
      if index_match:
        self.index = (index_match.group(1), int(index_match.group(2)))
      elif re.fullmatch(r"-?\d+", inner):
        self.index = (None, int(inner))
      else:
        raise TranslateError(f"index {text}")
      self.swizzle = match.group(3) or "xyzw"
      return
    match = re.fullmatch(r"x(\d+)\[([^\]]+)\](?:\.([xyzw]+))?", text)
    if match:  # indexable temp: x<n>[<register> + <constant>] or x<n>[<constant>]
      self.kind = "x"
      self.number = int(match.group(1))
      inner = match.group(2).replace(" ", "")
      index_match = re.fullmatch(r"(r\d+\.[xyzw])(?:\+(-?\d+))?", inner)
      if index_match:
        self.index = (index_match.group(1), int(index_match.group(2) or 0))
      elif re.fullmatch(r"-?\d+", inner):
        self.index = (None, int(inner))
      else:
        raise TranslateError(f"index {text}")
      self.swizzle = match.group(3) or "xyzw"
      return
    match = re.fullmatch(r"([rvots])(\d+)(?:\.([xyzw]+))?", text)
    if match:
      self.kind = match.group(1)
      self.number = int(match.group(2))
      self.swizzle = match.group(3) or "xyzw"
      return
    raise TranslateError(f"operand {text}")


# ---------------------------------------------------------------------------------------------
# Translator


def VectorType(base, count):
  return base if count == 1 else f"{base}{count}"


class Translator:

  def __init__(self, text, cso_bytes=None):
    lines = text.replace("\r", "").split("\n")
    start = next(i for i, line in enumerate(lines) if re.match(r"\s*ps_5_0\s*$", line))
    self.reflection = Reflection(lines[:start])
    self.body = [re.sub(r"^\s*(\d+\s+)?(0x[0-9A-Fa-f]+:\s*)?", "", line).strip() for line in lines[start + 1:]]
    self.cb_leaves = {}  # register -> leaves
    self.cb_names = {}  # register -> cbuffer name
    self.dynamic_cbs = set()
    self.icb = []
    self.icb_lits = []
    self.textures = {}  # register -> (name, hlsl type)
    self.samplers = {}
    self.structured = {}  # register -> (name, leaves)
    self.temps = 0
    self.early_depth = False
    self.code = []
    self.indent = "  "
    self.exact_icb, self.exact_imms = ExtractDxbcLiterals(cso_bytes) if cso_bytes is not None else (None, None)
    self.imm_cursor = 0

  # -- operand reads ----------------------------------------------------------------------------

  @staticmethod
  def Full(operand):
    """Source swizzle as 4 letters (a single letter selects one component for all)."""
    return operand.swizzle * 4 if len(operand.swizzle) == 1 else operand.swizzle

  def Components(self, operand, letters):
    """Source swizzle letters for the given dest positions."""
    return "".join(self.Full(operand)[COMPONENTS.index(letter)] for letter in letters)

  def Read(self, operand, components, kind):
    """Expression for the given source components (already swizzled letters) in kind f/i/u."""
    count = len(components)
    if operand.kind == "literal":
      values = [operand.literals[COMPONENTS.index(c) if len(operand.literals) > 1 else 0] for c in components]
      method = {"f": Literal.Float, "i": Literal.Int, "u": Literal.Uint}[kind]
      parts = [method(value) for value in values]
      if count == 1:
        expr = parts[0]
      elif all(part == parts[0] for part in parts):
        expr = f"({VectorType({'f': 'float', 'i': 'int', 'u': 'uint'}[kind], count)})({parts[0]})"
      else:
        expr = f"{VectorType({'f': 'float', 'i': 'int', 'u': 'uint'}[kind], count)}({', '.join(parts)})"
      return self.Modifiers(expr, operand, kind)

    if operand.kind in "rvo":
      expr = f"{operand.kind}{operand.number}.{components}"
      stored = "f"
    elif operand.kind == "x":
      expr = f"x{operand.number}[{self.Index(operand.index)}].{components}"
      stored = "f"
    elif operand.kind == "icb":
      expr = f"icb[{self.Index(operand.index)}].{components}"
      stored = "u"
    elif operand.kind == "cb":
      if operand.number in self.dynamic_cbs:
        expr = f"cb{operand.number}[{self.Index(operand.index)}].{components}"
        stored = "f"
      else:
        if operand.index[0] is not None:
          raise TranslateError("dynamic index into a struct cbuffer")
        expr = self.CbRead(operand.number, operand.index[1], components, kind)
        return self.Modifiers(expr, operand, kind)
    else:
      raise TranslateError(f"read {operand.kind}")
    return self.Modifiers(self.Convert(expr, stored, kind), operand, kind)

  @staticmethod
  def Convert(expr, stored, kind):
    if stored == kind:
      return expr
    return {"f": "asfloat", "i": "asint", "u": "asuint"}[kind] + f"({expr})"

  @staticmethod
  def Modifiers(expr, operand, kind):
    if operand.absolute:
      if kind != "f":
        raise TranslateError("abs on an integer operand")
      expr = f"abs({expr})"
    if operand.negate:
      expr = f"-{expr}"
    return expr

  def Index(self, index):
    register, constant = index
    if register is None:
      return str(constant)
    return f"asint({register}) + {constant}" if constant else f"asint({register})"

  def CbRead(self, number, register, components, kind):
    leaves = self.cb_leaves[number]
    parts = []
    for letter in components:
      leaf = leaves.get(register * 4 + COMPONENTS.index(letter))
      parts.append(leaf if leaf else (None, "0", "f"))
    return self.Combine(parts, kind)

  def Combine(self, parts, kind):
    """parts: (path, accessor, base). Groups one member into a swizzle, else builds a vector."""
    paths = {part[0] for part in parts}
    bases = {part[2] for part in parts}
    accessors = [part[1] for part in parts]
    if len(paths) == 1 and None not in paths and len(bases) == 1 and all(accessors):
      (path,), (base,) = paths, bases
      return self.Convert(f"{path}.{''.join(accessors)}", {"float": "f", "int": "i", "uint": "u"}[base], kind)
    singles = []
    for path, accessor, base in parts:
      if path is None:
        singles.append({"f": "0.0", "i": "0", "u": "0u"}[kind])
        continue
      expr = f"{path}.{accessor}" if accessor else path
      singles.append(self.Convert(expr, {"float": "f", "int": "i", "uint": "u"}[base], kind))
    if len(singles) == 1:
      return singles[0]
    return f"{VectorType({'f': 'float', 'i': 'int', 'u': 'uint'}[kind], len(singles))}({', '.join(singles)})"

  # -- writes ---------------------------------------------------------------------------------

  def Write(self, dest, expr, kind, saturate=False):
    if dest.kind == "null":
      return
    if saturate:
      expr = f"saturate({expr})"
    if kind != "f":
      expr = f"asfloat({expr})"
    if dest.kind == "x":
      self.Emit(f"x{dest.number}[{self.Index(dest.index)}].{dest.swizzle} = {expr};")
      return
    self.Emit(f"{dest.kind}{dest.number}.{dest.swizzle} = {expr};")

  def Emit(self, line):
    self.code.append(self.indent + line)

  # -- declarations ---------------------------------------------------------------------------

  def Declare(self, line):
    match = re.match(r"dcl_constantbuffer CB(\d+)\[(\d+)\], (\w+)", line)
    if match:
      number, size, mode = int(match.group(1)), int(match.group(2)), match.group(3)
      self.cb_sizes = getattr(self, "cb_sizes", {})
      self.cb_sizes[number] = size
      if mode == "dynamicIndexed":
        self.dynamic_cbs.add(number)
      return
    if line.startswith("dcl_globalFlags"):
      self.early_depth = "forceEarlyDepthStencil" in line
      return
    match = re.match(r"dcl_temps (\d+)", line)
    if match:
      self.temps = int(match.group(1))
      return
    match = re.match(r"dcl_indexableTemp x(\d+)\[(\d+)\], \d+", line)
    if match:
      self.indexable_temps = getattr(self, "indexable_temps", {})
      self.indexable_temps[int(match.group(1))] = int(match.group(2))
      return
    if line.startswith(("dcl_sampler", "dcl_resource", "dcl_input", "dcl_output")):
      return  # from the reflection
    raise TranslateError(f"declaration {line}")

  def Setup(self):
    reflection = self.reflection
    by_register = {}
    for name, kind, fmt, dim, bind in reflection.bindings:
      by_register[bind] = (name, kind, fmt, dim)
    for bind, (name, kind, fmt, dim) in by_register.items():
      number = int(bind[2:]) if bind.startswith("cb") else int(bind[1:])
      clean = name.replace(".T", "_T").replace(".S", "_S_s") if "." in name else name
      if kind == "cbuffer":
        self.cb_names[number] = name
        if number not in self.dynamic_cbs:
          leaves = {}
          BuildLeaves(reflection.cbuffers[name], 0, "", False, leaves)
          self.cb_leaves[number] = leaves
      elif kind in ("sampler", "sampler_c"):
        self.samplers[number] = (clean, "SamplerComparisonState" if kind == "sampler_c" else "SamplerState")
      elif kind == "texture" and dim == "r/o":
        element = reflection.structured[name]
        leaves = {}
        BuildLeaves(element.children, 0, "", True, leaves)
        self.structured[number] = (clean, leaves, element)
      elif kind == "texture":
        hlsl = {"2d": "Texture2D", "cube": "TextureCube", "3d": "Texture3D", "2darray": "Texture2DArray",
                "cubearray": "TextureCubeArray"}.get(dim)
        if hlsl is None or fmt not in ("float4", "float"):
          raise TranslateError(f"texture {name} {dim} {fmt}")
        self.textures[number] = (clean, f"{hlsl}<{fmt}>")
      else:
        raise TranslateError(f"binding {name} {kind}")

  # -- instructions ---------------------------------------------------------------------------

  def Translate(self):
    lines = self.body
    index = 0
    instructions = []
    while index < len(lines):
      line = lines[index]
      index += 1
      if not line or line.startswith("//"):
        continue
      if line.startswith("dcl_immediateConstantBuffer"):
        text = line
        while text.count("{") != text.count("}"):
          text += lines[index]
          index += 1
        for row in re.findall(r"\{\s*([^{}]+?)\s*\}", text[text.index("{") + 1:]):
          lits = [Literal(part) for part in row.split(",")]
          self.icb.append([lit.bits for lit in lits] + [0] * (4 - len(lits)))
          self.icb_lits.append(lits)
        continue
      if line.startswith("dcl_"):
        self.Declare(line)
        continue
      instructions.append(line)
    if self.exact_icb is not None:
      if len(self.icb) != len(self.exact_icb):
        raise TranslateError(f"DXBC ICB row count mismatch: asm={len(self.icb)} cso={len(self.exact_icb)}")
      for row_idx, (asm_lits, exact_row) in enumerate(zip(self.icb_lits, self.exact_icb)):
        for comp_idx, lit in enumerate(asm_lits):
          if not ExactWordMatchesAsmLiteral(lit, exact_row[comp_idx]):
            raise TranslateError(f"DXBC ICB mismatch at row {row_idx}[{comp_idx}] (ASM/CSO pair differs)")
      self.icb = self.exact_icb
    self.Setup()
    for line in instructions:
      self.Instruction(line)
    if self.exact_imms is not None and self.imm_cursor != len(self.exact_imms):
      raise TranslateError(f"DXBC immediate count mismatch: asm={self.imm_cursor} cso={len(self.exact_imms)}")

  def Instruction(self, line):
    # opcode up to the first space outside parentheses
    depth = 0
    split = len(line)
    for i, char in enumerate(line):
      if char == "(":
        depth += 1
      elif char == ")":
        depth -= 1
      elif char == " " and depth == 0:
        split = i
        break
    opcode, rest = line[:split], line[split:].strip()
    operands = [Operand(part) for part in SplitTop(rest)] if rest else []
    if self.exact_imms is not None:
      for operand in operands:
        if operand.kind == "literal":
          if self.imm_cursor >= len(self.exact_imms):
            raise TranslateError("DXBC immediate stream exhausted")
          exact_words = self.exact_imms[self.imm_cursor]
          self.imm_cursor += 1
          if len(exact_words) != len(operand.literals):
            raise TranslateError(f"DXBC immediate length mismatch: asm={len(operand.literals)} cso={len(exact_words)}")
          for lit, word in zip(operand.literals, exact_words):
            if not ExactWordMatchesAsmLiteral(lit, word):
              raise TranslateError(f"DXBC immediate mismatch against ASM literal '{lit.text}' (ASM/CSO pair differs)")
            lit.bits = word
    saturate = opcode.endswith("_sat")
    base = opcode[:-4] if saturate else opcode
    base_name = re.match(r"[a-z0-9_]+?(?=_indexable|\(|$)", base).group(0)

    if base_name in ("ret",):
      self.Emit("return;")
      return
    if base_name in ("if_nz", "if_z"):
      op = "!=" if base_name == "if_nz" else "=="
      # [branch]: the disassembly's if_nz/if_z is a real branch; without the attribute fxc may flatten
      # it and run both sides (the background composite got about twice as slow that way).
      self.Emit(f"[branch] if ({self.Read(operands[0], operands[0].swizzle[0], 'u')} {op} 0u) {{")
      self.indent += "  "
      return
    if base_name == "else":
      self.indent = self.indent[:-2]
      self.Emit("} else {")
      self.indent += "  "
      return
    if base_name in ("endif", "endloop"):
      self.indent = self.indent[:-2]
      self.Emit("}")
      return
    if base_name == "loop":
      self.Emit("[loop] while (true) {")
      self.indent += "  "
      return
    if base_name in ("breakc_nz", "breakc_z", "discard_nz", "discard_z"):
      op = "!=" if base_name.endswith("_nz") else "=="
      action = "break" if base_name.startswith("break") else "discard"
      self.Emit(f"if ({self.Read(operands[0], operands[0].swizzle[0], 'u')} {op} 0u) {action};")
      return
    if base_name == "break":
      self.Emit("break;")
      return
    if base_name == "continue":
      self.Emit("continue;")
      return

    dest = operands[0]
    mask = dest.swizzle if dest.kind != "null" else "x"
    count = len(mask)

    def Src(i, kind="f"):
      return self.Read(operands[i], self.Components(operands[i], mask), kind)

    binary = {"add": "+", "mul": "*", "div": "/"}
    if base_name in binary:
      self.Write(dest, f"{Src(1)} {binary[base_name]} {Src(2)}", "f", saturate)
    elif base_name in ("min", "max"):
      self.Write(dest, f"{base_name}({Src(1)}, {Src(2)})", "f", saturate)
    elif base_name == "mad":
      self.Write(dest, f"{Src(1)} * {Src(2)} + {Src(3)}", "f", saturate)
    elif base_name in ("dp2", "dp3", "dp4"):
      size = int(base_name[2])
      a = self.Read(operands[1], self.Full(operands[1])[:size], "f")
      b = self.Read(operands[2], self.Full(operands[2])[:size], "f")
      self.Write(dest, f"dot({a}, {b})", "f", saturate)
    elif base_name in ("rsq", "rcp", "sqrt", "log", "exp", "frc", "round_z", "round_ni", "round_pi", "round_ne",
                       "deriv_rtx_coarse", "deriv_rty_coarse"):
      # fxc compiles round() to round_ne.
      function = {"rsq": "rsqrt", "rcp": "rcp", "sqrt": "sqrt", "log": "log2", "exp": "exp2", "frc": "frac",
                  "round_z": "trunc", "round_ni": "floor", "round_pi": "ceil", "round_ne": "round",
                  "deriv_rtx_coarse": "ddx_coarse", "deriv_rty_coarse": "ddy_coarse"}
      self.Write(dest, f"{function[base_name]}({Src(1)})", "f", saturate)
    elif base_name == "mov":
      self.Write(dest, Src(1), "f", saturate)
    elif base_name == "movc":
      condition = Src(1, "u")
      zero = "0u" if count == 1 else f"(uint{count})0"
      self.Write(dest, f"({condition} != {zero}) ? {Src(2)} : {Src(3)}", "f", saturate)
    elif base_name == "swapc":
      # swapc dst0, dst1, cond, src1, src2: if cond != 0 -> (dst0 = src2, dst1 = src1),
      # else -> (dst0 = src1, dst1 = src2). Compute both before writing to handle register aliasing.
      dst0, dst1, cond_op, src1_op, src2_op = operands[:5]
      self.Emit("{")
      for idx, (dst_op, if_true, if_false) in enumerate(((dst0, src2_op, src1_op), (dst1, src1_op, src2_op))):
        if dst_op.kind == "null":
          continue
        m = dst_op.swizzle
        c = len(m)
        cond = self.Read(cond_op, self.Components(cond_op, m), "u")
        zero = "0u" if c == 1 else f"(uint{c})0"
        t_val = self.Read(if_true, self.Components(if_true, m), "f")
        f_val = self.Read(if_false, self.Components(if_false, m), "f")
        self.Emit(f"{VectorType('float', c)} _swap{idx} = ({cond} != {zero}) ? {t_val} : {f_val};")
      for idx, dst_op in enumerate((dst0, dst1)):
        if dst_op.kind != "null":
          self.Write(dst_op, f"_swap{idx}", "f", saturate)
      self.Emit("}")
    elif base_name in ("lt", "ge", "eq", "ne", "ilt", "ige", "ieq", "ine", "ult", "uge"):
      kind = "f" if base_name in ("lt", "ge", "eq", "ne") else ("u" if base_name[0] == "u" else "i")
      op = {"lt": "<", "ge": ">=", "eq": "==", "ne": "!="}[base_name[-2:]]
      self.Write(dest, f"-({VectorType('int', count)})({Src(1, kind)} {op} {Src(2, kind)})", "i")
    elif base_name in ("and", "or", "xor"):
      op = {"and": "&", "or": "|", "xor": "^"}[base_name]
      self.Write(dest, f"{Src(1, 'u')} {op} {Src(2, 'u')}", "u")
    elif base_name == "not":
      self.Write(dest, f"~{Src(1, 'u')}", "u")
    elif base_name == "iadd":
      self.Write(dest, f"{Src(1, 'i')} + {Src(2, 'i')}", "i")
    elif base_name == "imul":
      # imul dst_hi, dst_lo, a, b: only the low 32 bits are supported.
      if dest.kind != "null":
        raise TranslateError("imul high result")
      low = operands[1]
      self.Write(low, f"{self.Read(operands[2], self.Components(operands[2], low.swizzle), 'i')} * "
                      f"{self.Read(operands[3], self.Components(operands[3], low.swizzle), 'i')}", "i")
    elif base_name == "ishl":
      self.Write(dest, f"{Src(1, 'i')} << ({Src(2, 'u')} & 31u)", "i")
    elif base_name == "ushr":
      self.Write(dest, f"{Src(1, 'u')} >> ({Src(2, 'u')} & 31u)", "u")
    elif base_name == "ishr":
      self.Write(dest, f"{Src(1, 'i')} >> ({Src(2, 'u')} & 31u)", "i")
    elif base_name == "ftou":
      self.Write(dest, f"({VectorType('uint', count)})({Src(1)})", "u")
    elif base_name == "ftoi":
      self.Write(dest, f"({VectorType('int', count)})({Src(1)})", "i")
    elif base_name == "utof":
      self.Write(dest, f"({VectorType('float', count)})({Src(1, 'u')})", "f")
    elif base_name == "itof":
      self.Write(dest, f"({VectorType('float', count)})({Src(1, 'i')})", "f")
    elif base_name == "sincos":
      # sincos dst_sin, dst_cos, src. Both results are computed before either is written: an output
      # may overwrite the source register the other one still reads (e.g. sincos r0.x, r0.y, r0.yx).
      outputs = [(which, function) for which, function in ((operands[0], "sin"), (operands[1], "cos"))
                 if which.kind != "null"]
      aliased = len(outputs) == 2 and any(
          (which.kind, which.number) == (operands[2].kind, operands[2].number) for which, _ in outputs)
      if aliased:
        self.Emit("{")
      for which, function in outputs:
        source = self.Read(operands[2], self.Components(operands[2], which.swizzle), "f")
        if aliased:
          self.Emit(f"{VectorType('float', len(which.swizzle))} _{function} = {function}({source});")
        else:
          self.Write(which, f"{function}({source})", "f", saturate)
      if aliased:
        for which, function in outputs:
          self.Write(which, f"_{function}", "f", saturate)
        self.Emit("}")
    elif base_name.startswith("sample"):
      self.Sample(base_name, opcode, operands, mask, saturate)
    elif base_name == "ld_structured":
      self.LoadStructured(operands, mask)
    elif base_name == "resinfo":
      self.ResInfo(opcode, operands, mask)
    else:
      raise TranslateError(f"opcode {opcode}")

  def ResourceSelect(self, resource, mask):
    return self.Components(resource, mask)

  def Sample(self, base_name, opcode, operands, mask, saturate):
    dest, coord, resource, sampler = operands[:4]
    texture, hlsl_type = self.textures[resource.number]
    sampler_name = self.samplers[sampler.number][0]
    if "texturecubearray" in opcode:
      dims = 4
    elif "texturecube" in opcode or "texture3d" in opcode or "texture2darray" in opcode:
      dims = 3
    else:
      dims = 2
    uv = self.Read(coord, self.Full(coord)[:dims], "f")
    select = self.ResourceSelect(resource, mask)
    if base_name == "sample":
      call = f"{texture}.Sample({sampler_name}, {uv})"
    elif base_name == "sample_l":
      call = f"{texture}.SampleLevel({sampler_name}, {uv}, {self.Read(operands[4], operands[4].swizzle[0], 'f')})"
    elif base_name == "sample_b":
      call = f"{texture}.SampleBias({sampler_name}, {uv}, {self.Read(operands[4], operands[4].swizzle[0], 'f')})"
    elif base_name == "sample_d" and dims == 2:
      ddx, ddy = (self.Read(operand, self.Full(operand)[:dims], "f") for operand in operands[4:6])
      call = f"{texture}.SampleGrad({sampler_name}, {uv}, {ddx}, {ddy})"
    elif base_name == "sample_l_aoffimmi" and dims == 2:
      offset = re.search(r"\((-?\d+),(-?\d+),-?\d+\)", opcode)
      level = self.Read(operands[4], operands[4].swizzle[0], "f")
      call = f"{texture}.SampleLevel({sampler_name}, {uv}, {level}, int2({offset[1]}, {offset[2]}))"
    elif base_name in ("sample_c_lz", "sample_c"):
      method = "SampleCmpLevelZero" if base_name == "sample_c_lz" else "SampleCmp"
      reference = self.Read(operands[4], operands[4].swizzle[0], "f")
      self.Write(dest, f"{texture}.{method}({sampler_name}, {uv}, {reference})", "f", saturate)
      return
    else:
      raise TranslateError(f"sample {opcode}")
    self.Write(dest, f"{call}.{select}", "f", saturate)

  def LoadStructured(self, operands, mask):
    dest, index, offset, resource = operands
    name, leaves, _ = self.structured[resource.number]
    if offset.kind != "literal":
      raise TranslateError("dynamic structured offset")
    base_dword = offset.literals[0].bits // 4
    element = self.Read(index, index.swizzle[0], "u")
    parts = []
    for letter in self.ResourceSelect(resource, mask):
      leaf = leaves.get(base_dword + COMPONENTS.index(letter))
      if leaf is None:
        raise TranslateError("structured padding read")
      path, accessor, base = leaf
      parts.append((f"{name}[{element}].{path}", accessor, base))
    self.Write(dest, self.Combine(parts, "u"), "u")

  def ResInfo(self, opcode, operands, mask):
    dest, mip, resource = operands
    texture, _ = self.textures[resource.number]
    level = self.Read(mip, mip.swizzle[0], "u")
    select = self.ResourceSelect(resource, mask)
    as_uint = "resinfo_uint" in opcode
    self.Emit("{")
    self.Emit(f"  uint width, height, levels;")
    self.Emit(f"  {texture}.GetDimensions({level}, width, height, levels);")
    if as_uint:
      self.Emit(f"  {dest.kind}{dest.number}.{dest.swizzle} = asfloat(uint4(width, height, 0u, levels).{select});")
    elif "rcpfloat" in opcode:
      self.Emit(f"  {dest.kind}{dest.number}.{dest.swizzle} = (1.0 / float4(width, height, 1, levels)).{select};")
    else:
      self.Emit(f"  {dest.kind}{dest.number}.{dest.swizzle} = float4(width, height, 0, levels).{select};")
    self.Emit("}")

  # -- output ---------------------------------------------------------------------------------

  def Source(self, title):
    reflection = self.reflection
    out = [f"// {title}\n// Translated from the fxc disassembly by scripts/asm_to_hlsl.py.\n\n"]
    for number, (name, leaves, element) in sorted(self.structured.items()):
      struct_name = element.struct_name or f"{name}_element"
      out.append(f"struct {struct_name}\n{{\n" + "".join(DeclareMembers(element.children, "  ")) + "};\n\n")
    for number, name in sorted(self.cb_names.items()):
      if number in self.dynamic_cbs:
        out.append(f"cbuffer {name} : register(b{number})\n{{\n  float4 cb{number}[{self.cb_sizes[number]}];\n}}\n\n")
        continue
      out.append(f"cbuffer {name} : register(b{number})\n{{\n" + "".join(DeclareMembers(reflection.cbuffers[name], "  "))
                 + "}\n\n")
    for number, (name, kind) in sorted(self.samplers.items()):
      out.append(f"{kind} {name} : register(s{number});\n")
    for number, (name, hlsl) in sorted(self.textures.items()):
      out.append(f"{hlsl} {name} : register(t{number});\n")
    for number, (name, leaves, element) in sorted(self.structured.items()):
      out.append(f"StructuredBuffer<{element.struct_name or name + '_element'}> {name} : register(t{number});\n")
    if self.icb:
      rows = ",\n".join("  uint4(" + ", ".join(f"0x{value:08x}" for value in row) + ")" for row in self.icb)
      out.append(f"\nstatic const uint4 icb[{len(self.icb)}] = {{\n{rows}\n}};\n")

    params = []
    for name, semantic_index, register in reflection.inputs:
      params.append(f"  float4 v{register} : {name}{semantic_index}")
    for name, semantic_index, register in reflection.outputs:
      params.append(f"  out float4 o{register} : {name}{semantic_index}")
    out.append("\n#define cmp -\n")  # like a 3Dmigoto decompile (tools look for it)
    out.append("\n" + ("[earlydepthstencil]\n" if self.early_depth else "")
               + "void main(\n" + ",\n".join(params) + ")\n{\n")
    if self.temps:
      out.append("  float4 " + ", ".join(f"r{i} = 0" for i in range(self.temps)) + ";\n")
    for number, size in sorted(getattr(self, "indexable_temps", {}).items()):
      out.append(f"  float4 x{number}[{size}];\n")
    for name, semantic_index, register in reflection.outputs:
      out.append(f"  o{register} = 0;\n")
    out.append("\n".join(self.code) + "\n}\n")
    return "".join(out)


def TranslateText(text, title, cso_bytes=None):
  translator = Translator(text, cso_bytes=cso_bytes)
  translator.Translate()
  return translator.Source(title)


def main():
  if len(sys.argv) < 3:
    print(__doc__)
    return 1
  src_dir, out_dir = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
  cso_dir = src_dir.parent / "cso"
  needle = sys.argv[3] if len(sys.argv) > 3 else None
  out_dir.mkdir(parents=True, exist_ok=True)
  done, failed = 0, []
  for path in sorted(src_dir.glob("0x*.ps_5_0.asm")):
    text = path.read_text(errors="replace")
    if needle and needle not in text:
      continue
    cso_path = cso_dir / path.name.replace(".asm", ".cso")
    cso_bytes = cso_path.read_bytes() if cso_path.exists() else None
    try:
      source = TranslateText(text, path.name, cso_bytes=cso_bytes)
    except (TranslateError, KeyError, IndexError, ValueError) as error:
      failed.append(f"{path.name}: {error}")
      continue
    (out_dir / path.name.replace(".asm", ".hlsl")).write_text(source)
    done += 1
  print(f"{done} translated, {len(failed)} failed")
  for line in failed[:30]:
    print("  " + line)
  return 0


if __name__ == "__main__":
  sys.exit(main())
