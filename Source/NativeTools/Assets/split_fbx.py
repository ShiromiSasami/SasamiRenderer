#!/usr/bin/env python3
"""Split a binary FBX (7.x, 64-bit node headers) into N part files, each under a size limit.

The geometry is not re-encoded: property bytes (including zlib-compressed arrays) are copied
verbatim and only the node end offsets and the footer are rewritten. Geometries are cut into
contiguous runs in file order, so loading the parts in order yields the meshes in the original
order. Each part carries the shared header sections, its geometries, the models that own them,
every ancestor model, and the materials / textures / videos / attributes / animation reachable
from those models. Objects no part reaches (models without geometry, orphan curves) go to part 0.

The loader (Source/Application/Loader/SplitModelParts.cpp) reads X.part00.fbx, X.part01.fbx, ...
when X.fbx itself is missing.

Usage:
  split_fbx.py <in.fbx> --parts 3 [--out-dir DIR] [--max-mb 95]
  split_fbx.py <in.fbx> --verify <part0> <part1> ...
"""
import argparse
import os
import struct
import sys

HEADER_SIZE = 27
NODE_HEADER = 25  # end, propCount, propLen (u64 each), nameLen (u8)
NULL_RECORD = b"\0" * NODE_HEADER
SCALAR_SIZES = {"Y": 2, "C": 1, "I": 4, "F": 4, "D": 8, "L": 8}


class Node:
    __slots__ = ("name", "prop_count", "props_raw", "children", "has_null")

    def __init__(self, name, prop_count, props_raw, children, has_null):
        self.name = name
        self.prop_count = prop_count
        self.props_raw = props_raw
        self.children = children
        self.has_null = has_null

    def first_prop(self):
        """Decode the first property (object id for Objects children, connection type for C)."""
        if self.prop_count == 0:
            return None
        return decode_props(self.props_raw, 1)[0]


def decode_props(raw, limit=None):
    out = []
    p = 0
    while p < len(raw) and (limit is None or len(out) < limit):
        t = chr(raw[p])
        p += 1
        if t in SCALAR_SIZES:
            fmt = {"Y": "<h", "C": "<b", "I": "<i", "F": "<f", "D": "<d", "L": "<q"}[t]
            out.append(struct.unpack_from(fmt, raw, p)[0])
            p += SCALAR_SIZES[t]
        elif t in "SR":
            n = struct.unpack_from("<I", raw, p)[0]
            out.append(bytes(raw[p + 4:p + 4 + n]))
            p += 4 + n
        else:
            _, _, comp_len = struct.unpack_from("<III", raw, p)
            out.append(None)
            p += 12 + comp_len
    return out


def parse_node(data, offset):
    end, prop_count, prop_len = struct.unpack_from("<QQQ", data, offset)
    if end == 0:
        return None, offset + NODE_HEADER
    name_len = data[offset + NODE_HEADER - 1]
    name_start = offset + NODE_HEADER
    name = bytes(data[name_start:name_start + name_len])
    props_start = name_start + name_len
    props_raw = data[props_start:props_start + prop_len]
    p = props_start + prop_len
    children = []
    has_null = False
    while p < end:
        child, nxt = parse_node(data, p)
        p = nxt
        if child is None:
            has_null = True
            break
        children.append(child)
    if p != end:
        raise ValueError(f"node {name!r} at {offset}: children end at {p}, header says {end}")
    return Node(name, prop_count, props_raw, children, has_null), end


def parse_file(path):
    with open(path, "rb") as f:
        data = memoryview(f.read())
    if bytes(data[:20]) != b"Kaydara FBX Binary  ":
        raise ValueError(f"{path}: not a binary FBX")
    version = struct.unpack_from("<I", data, 23)[0]
    if version < 7500:
        raise ValueError(f"{path}: version {version} uses 32-bit node headers; only 7500+ is supported")
    top = []
    offset = HEADER_SIZE
    while True:
        node, offset = parse_node(data, offset)
        if node is None:
            break
        top.append(node)
    footer_code = bytes(data[offset:offset + 16])
    return data, version, top, footer_code


def node_size(node):
    size = NODE_HEADER + len(node.name) + len(node.props_raw)
    size += sum(node_size(c) for c in node.children)
    if node.has_null:
        size += NODE_HEADER
    return size


def write_node(out, node, offset):
    end = offset + node_size(node)
    out += struct.pack("<QQQB", end, node.prop_count, len(node.props_raw), len(node.name))
    out += node.name
    out += node.props_raw
    pos = offset + NODE_HEADER + len(node.name) + len(node.props_raw)
    for child in node.children:
        pos = write_node(out, child, pos)
    if node.has_null:
        out += NULL_RECORD
        pos += NODE_HEADER
    assert pos == end
    return end


def serialize(header, version, top, footer_code):
    out = bytearray(header)
    pos = len(out)
    for node in top:
        pos = write_node(out, node, pos)
    out += NULL_RECORD
    out += footer_code
    pad = 16 - (len(out) % 16)
    out += b"\0" * pad
    out += b"\0" * 4
    out += struct.pack("<I", version)
    out += b"\0" * 120
    out += bytes([0xF8, 0x5A, 0x8C, 0x6A, 0xDE, 0xF5, 0xD9, 0x7E,
                  0xEC, 0xE9, 0x0C, 0xE3, 0x75, 0x8F, 0x29, 0x0B])
    return bytes(out)


def find(top, name):
    for node in top:
        if node.name == name:
            return node
    raise ValueError(f"missing top-level node {name!r}")


def make_node(name, props_raw, prop_count, children, has_null):
    return Node(name, prop_count, props_raw, children, has_null)


def int_prop(value):
    return b"I" + struct.pack("<i", value)


def rebuild_definitions(defs, kinds_in_part):
    """Recount Definitions/ObjectType/Count for the object kinds a part keeps."""
    counts = {}
    for kind in kinds_in_part:
        counts[kind] = counts.get(kind, 0) + 1
    children = []
    total = 0
    for child in defs.children:
        if child.name == b"ObjectType":
            kind = child.first_prop()
            if kind == b"GlobalSettings":
                count = 1
            else:
                count = counts.get(kind, 0)
                if count == 0:
                    continue
            total += count
            grand = [make_node(g.name, int_prop(count), 1, g.children, g.has_null) if g.name == b"Count" else g
                     for g in child.children]
            children.append(make_node(child.name, child.props_raw, child.prop_count, grand, child.has_null))
        else:
            children.append(child)
    final = []
    for child in children:
        if child.name == b"Count":
            final.append(make_node(child.name, int_prop(total), 1, child.children, child.has_null))
        else:
            final.append(child)
    return make_node(defs.name, defs.props_raw, defs.prop_count, final, defs.has_null)


def plan_parts(top, part_count):
    objects = find(top, b"Objects")
    conns = find(top, b"Connections")
    kind = {}
    for obj in objects.children:
        kind[obj.first_prop()] = obj.name
    edges = []  # (child, parent) in file order
    for c in conns.children:
        props = decode_props(c.props_raw, 3)
        edges.append((props[1], props[2]))
    parents_of = {}
    children_of = {}
    for child, parent in edges:
        parents_of.setdefault(child, []).append(parent)
        children_of.setdefault(parent, []).append(child)

    geometries = [o for o in objects.children if o.name == b"Geometry"]
    sizes = [node_size(g) for g in geometries]
    total = sum(sizes)
    groups = []
    acc = 0
    current = []
    for g, s in zip(geometries, sizes):
        target = total * (len(groups) + 1) / part_count
        if current and acc + s / 2 > target and len(groups) < part_count - 1:
            groups.append(current)
            current = []
        current.append(g.first_prop())
        acc += s
    groups.append(current)

    always = {i for i, k in kind.items() if k in (b"AnimationStack", b"AnimationLayer")}
    part_sets = []
    for group in groups:
        keep = set(always)
        stack = []
        for gid in group:
            keep.add(gid)
            for parent in parents_of.get(gid, []):
                if kind.get(parent) == b"Model":
                    stack.append(parent)
        # Owning models and every ancestor model.
        models = set()
        while stack:
            m = stack.pop()
            if m in models:
                continue
            models.add(m)
            for parent in parents_of.get(m, []):
                if kind.get(parent) == b"Model":
                    stack.append(parent)
        keep |= models
        # Everything hanging below the kept models / geometries, except other models and geometries.
        frontier = list(models) + list(group)
        while frontier:
            n = frontier.pop()
            for child in children_of.get(n, []):
                if child in keep or kind.get(child) in (b"Model", b"Geometry", None):
                    continue
                keep.add(child)
                frontier.append(child)
        part_sets.append(keep)

    reached = set().union(*part_sets)
    leftovers = [i for i in kind if i not in reached]
    # Leftovers (models without geometry, orphan curves) and what they pull in go to part 0,
    # together with their ancestor models, so the union of the parts is the whole file.
    stack = list(leftovers)
    while stack:
        n = stack.pop()
        if n in part_sets[0]:
            continue
        part_sets[0].add(n)
        for parent in parents_of.get(n, []):
            if kind.get(parent) == b"Model":
                stack.append(parent)
        for child in children_of.get(n, []):
            if kind.get(child) not in (b"Model", b"Geometry", None):
                stack.append(child)
    return part_sets, kind


def build_part(top, keep, kind):
    out = []
    for node in top:
        if node.name == b"Objects":
            kids = [o for o in node.children if o.first_prop() in keep]
            out.append(make_node(node.name, node.props_raw, node.prop_count, kids, node.has_null))
        elif node.name == b"Connections":
            kids = []
            for c in node.children:
                props = decode_props(c.props_raw, 3)
                child_ok = props[1] in keep
                parent_ok = props[2] == 0 or props[2] in keep
                if child_ok and parent_ok:
                    kids.append(c)
            out.append(make_node(node.name, node.props_raw, node.prop_count, kids, node.has_null))
        elif node.name == b"Definitions":
            out.append(rebuild_definitions(node, [kind[i] for i in keep]))
        else:
            out.append(node)
    return out


def part_path(out_dir, src, index):
    stem, ext = os.path.splitext(os.path.basename(src))
    return os.path.join(out_dir, f"{stem}.part{index:02d}{ext}")


def ids_of(top, name):
    return [o.first_prop() for o in find(top, b"Objects").children if o.name == name]


def verify(src, parts, max_bytes):
    ok = True

    def report(good, text):
        nonlocal ok
        print(("OK  " if good else "NG  ") + text)
        ok = ok and good

    _, _, src_top, _ = parse_file(src)
    src_objects = {o.first_prop(): o for o in find(src_top, b"Objects").children}
    src_geos = ids_of(src_top, b"Geometry")
    all_ids = set()
    geo_seq = []
    for path in parts:
        size = os.path.getsize(path)
        report(size < max_bytes, f"{os.path.basename(path)}: {size / 1e6:.1f} MB < {max_bytes / 1e6:.0f} MB")
        data, _, top, _ = parse_file(path)  # re-parse checks every end offset
        objs = find(top, b"Objects").children
        same = all(bytes(o.props_raw) == bytes(src_objects[o.first_prop()].props_raw) and
                   node_size(o) == node_size(src_objects[o.first_prop()]) for o in objs)
        report(same, f"{os.path.basename(path)}: {len(objs)} objects byte-identical in size and properties")
        all_ids |= {o.first_prop() for o in objs}
        geo_seq += ids_of(top, b"Geometry")
    report(all_ids == set(src_objects), f"union of part objects == source objects ({len(src_objects)})")
    report(geo_seq == src_geos, f"geometries appear once each, in source order ({len(src_geos)})")
    return ok


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("src")
    ap.add_argument("--parts", type=int, default=3)
    ap.add_argument("--out-dir")
    ap.add_argument("--max-mb", type=float, default=95.0)
    ap.add_argument("--verify", nargs="+", metavar="PART")
    args = ap.parse_args()
    max_bytes = int(args.max_mb * 1e6)

    if args.verify:
        return 0 if verify(args.src, args.verify, max_bytes) else 1

    data, version, top, footer_code = parse_file(args.src)
    header = bytes(data[:HEADER_SIZE])
    part_sets, kind = plan_parts(top, args.parts)
    out_dir = args.out_dir or os.path.dirname(os.path.abspath(args.src))
    os.makedirs(out_dir, exist_ok=True)
    written = []
    for i, keep in enumerate(part_sets):
        blob = serialize(header, version, build_part(top, keep, kind), footer_code)
        path = part_path(out_dir, args.src, i)
        with open(path, "wb") as f:
            f.write(blob)
        geos = sum(1 for k in keep if kind[k] == b"Geometry")
        print(f"wrote {path}: {len(blob) / 1e6:.1f} MB, {geos} geometries, {len(keep)} objects")
        written.append(path)
    return 0 if verify(args.src, written, max_bytes) else 1


if __name__ == "__main__":
    sys.exit(main())
