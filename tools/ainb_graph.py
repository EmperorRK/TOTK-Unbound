"""Read, change and write AI graphs (AINB 0x407) of the kind ZGW's dye controllers are: nodes with properties, inputs,
outputs, plugs and queries, and no attachments, vectors, expressions or embedded graphs. Our own reading of the format,
from the files themselves (tools/fast_quick_menu.py has the first part of it).

The file, in the order it is written:
    header       0x74 bytes. u32 at 0x0c commands, 0x10 nodes, 0x14 query nodes; 0x20 to 0x70 section offsets and,
                 at 0x60, the string pool offset of the category. The file's name is the pool's first string.
    commands     24 bytes each: name, GUID, the node it starts.
    nodes        60 bytes each: u16 type, s16 index, u8 flags at +6 (1: a query), name and name hash at +8 and +0x0c,
                 the offset of its parameter block at +0x14, its queries (u16 first, u16 count in the query table) at
                 +0x24 and a GUID at +0x2c.
    global       0x30 bytes, the empty global parameters these files have.
    blocks       one per node: 6 property ranges (u32 first, count), 6 input/output ranges (u32 first input, count,
                 first output, count), 10 plug infos (u8 count, u8 first), the file offsets of the plugs and the plugs
                 (the node at the other end and a name, 8 bytes, some 16; kind 0 lists the nodes that read a
                 query's outputs, kind 2 the children of a node that runs others).
    properties   6 offsets, then the arrays by type (int, bool, float, string, vec3, user-defined), 12 bytes each:
                 name, flags, value.
    parameters   12 offsets (inputs, outputs per type), then the arrays. An input is 16 bytes (20 for a user-defined
                 type): name, s16 source node and s16 its output (-1 for none), flags, default; an output 4 (8): its name,
                 the top bit set on some.
    nodes list   the 0x38 section, (u32 node, u32) pairs.
    queries      the query table: per query the rank of its node among the query nodes.
    tail         the small sections from 0x5c on, held as they are.
    strings      the string pool, NUL-terminated, to the end of the file.

Parsing then writing a file gives the same bytes back; anything outside that shape is refused with ValueError.
"""
from __future__ import annotations

import struct

USES_DEFAULT = 0x800000    # input flag: the default stands, no node feeds it
HEADER, COMMAND, NODE, GLOBAL, BLOCK_HEAD = 0x74, 24, 60, 0x30, 164
PLUG_KINDS, TYPES = 10, 6
SIMULTANEOUS = 3     # node type: runs its children side by side
GENERIC, CHILD, STRING_PLUG = 0, 2, 4   # plug kinds: readers of a query's outputs, children, a string input's source
INT, BOOL, FLOAT, STRING, VEC3, USER = range(TYPES)
INPUT_SIZE = (16, 16, 16, 16, 24, 20)
OUTPUT_SIZE = (4, 4, 4, 4, 4, 8)
PROPERTY_SIZE = 12
QUERY_FLAG = 1
# Header fields that hold a file offset, by the section they point into.
SECTION_FIELDS = {0x20: 'global', 0x2c: 'properties', 0x3c: 'properties', 0x40: 'properties', 0x34: 'parameters',
                  0x38: 'list', 0x30: 'queries', 0x4c: 'queries', 0x50: 'queries', 0x24: 'strings'}
TAIL_FIELDS = (0x28, 0x48, 0x5c, 0x68, 0x6c, 0x70)
ZERO_FIELDS = (0x08, 0x18, 0x1c, 0x44, 0x54, 0x58, 0x64)   # 0x44: the expressions, none here


def _u32(b, at):
    return struct.unpack_from('<I', b, at)[0]


def murmur3(text, seed=0):
    """MurmurHash3 x86 32 of text's UTF-8 bytes: the hash of a node's name at +0x0c."""
    data = text.encode()
    h, c1, c2 = seed, 0xcc9e2d51, 0x1b873593
    rotl = lambda x, r: ((x << r) | (x >> (32 - r))) & 0xffffffff
    end = len(data) & ~3
    for i in range(0, end, 4):
        k = rotl(int.from_bytes(data[i:i + 4], 'little') * c1 & 0xffffffff, 15) * c2 & 0xffffffff
        h = (rotl(h ^ k, 13) * 5 + 0xe6546b64) & 0xffffffff
    k = int.from_bytes(data[end:], 'little')
    if len(data) & 3:
        h ^= rotl(k * c1 & 0xffffffff, 15) * c2 & 0xffffffff
    h ^= len(data)
    for shift, mul in ((16, 0x85ebca6b), (13, 0xc2b2ae35)):
        h = (h ^ (h >> shift)) * mul & 0xffffffff
    return h ^ (h >> 16)


class Node:
    def __init__(self, entry, properties, inputs, outputs, plugs, queries):
        self.entry = bytearray(entry)       # the 60 bytes; the block offset and queries are written anew
        self.properties = properties        # per type: list of 12-byte entries
        self.inputs = inputs                # per type: list of entries
        self.outputs = outputs
        self.plugs = plugs                  # per kind: list of entries, each starting with a node and a name
        self.queries = queries              # node indices

    @property
    def type(self):
        return struct.unpack_from('<H', self.entry, 0)[0]

    @property
    def flags(self):
        return self.entry[6]

    def plug(self, kind):
        """(node, name offset) of each plug of a kind."""
        return [struct.unpack_from('<iI', p) for p in self.plugs[kind]]


class Graph:
    def __init__(self, data):
        b = bytes(data)
        if b[:4] != b'AIB ' or _u32(b, 4) != 0x407:
            raise ValueError('not an AINB 0x407 file')
        if any(_u32(b, f) for f in ZERO_FIELDS):
            raise ValueError('AINB with sections this reader does not know')
        self.header = bytearray(b[:HEADER])
        commands, count = _u32(b, 0x0c), _u32(b, 0x10)
        nodes_at = HEADER + commands * COMMAND
        self.commands = b[HEADER:nodes_at]
        start = {name: _u32(b, f) for f, name in SECTION_FIELDS.items()}
        for f, name in SECTION_FIELDS.items():
            if _u32(b, f) != start[name]:
                raise ValueError('AINB sections in an unknown order')
        self.pool = b[start['strings']:]
        blocks = [_u32(b, nodes_at + i * NODE + 0x14) for i in range(count)]
        if start['global'] != nodes_at + count * NODE or b[start['global']:start['global'] + GLOBAL] != bytes(GLOBAL):
            raise ValueError('AINB global parameters are not empty')
        if blocks != sorted(blocks) or (count and blocks[0] != start['global'] + GLOBAL):
            raise ValueError('AINB parameter blocks in an unknown order')
        ends = blocks[1:] + [start['properties']]
        props_at = [_u32(b, start['properties'] + 4 * t) for t in range(TYPES)] + [start['parameters']]
        io_at = [_u32(b, start['parameters'] + 4 * t) for t in range(2 * TYPES)] + [start['list']]
        for t in (VEC3, USER):
            if props_at[t + 1] != props_at[t]:
                raise ValueError('AINB with vector or user-defined properties')
        if io_at[2 * VEC3 + 2] != io_at[2 * VEC3]:
            raise ValueError('AINB with vector parameters')
        tail = min(_u32(b, f) for f in TAIL_FIELDS)
        if tail < start['queries'] or (tail - start['queries']) % 4:
            raise ValueError('AINB query table of unknown size')
        table = [_u32(b, a) for a in range(start['queries'], tail, 4)]
        self.list = b[start['list']:start['queries']]
        self.tail = b[tail:start['strings']]
        self.tail_fields = {f: _u32(b, f) - tail for f in TAIL_FIELDS}
        entries = [b[nodes_at + i * NODE:nodes_at + (i + 1) * NODE] for i in range(count)]
        query_nodes = [i for i in range(count) if entries[i][6] & QUERY_FLAG]
        if len(query_nodes) != _u32(b, 0x14):
            raise ValueError('AINB query count does not match its nodes')

        def array(at, t, first, n, size, end):
            lo, hi = at[t] + first * size, at[t] + (first + n) * size
            if hi > end:
                raise ValueError('AINB parameter outside its array')
            return [b[a:a + size] for a in range(lo, hi, size)]

        self.nodes = []
        for i, block in enumerate(blocks):
            if struct.unpack_from('<h', entries[i], 2)[0] != i:
                raise ValueError(f'AINB node {i} out of place')
            properties = [array(props_at, t, *struct.unpack_from('<2I', b, block + 8 * t), PROPERTY_SIZE, props_at[t + 1])
                          for t in range(TYPES)]
            inputs, outputs = [], []
            for t in range(TYPES):
                fi, ci, fo, co = struct.unpack_from('<4I', b, block + 48 + 16 * t)
                inputs.append(array(io_at, 2 * t, fi, ci, INPUT_SIZE[t], io_at[2 * t + 1]))
                outputs.append(array(io_at, 2 * t + 1, fo, co, OUTPUT_SIZE[t], io_at[2 * t + 2]))
            infos = [(b[block + 144 + 2 * k], b[block + 145 + 2 * k]) for k in range(PLUG_KINDS)]
            total = sum(c for c, _ in infos)
            offsets = [_u32(b, block + BLOCK_HEAD + 4 * j) for j in range(total)]
            bounds = offsets + [ends[i]]
            if bounds[0] != block + BLOCK_HEAD + 4 * total or any(
                    z - a < 8 or (z - a) % 8 for a, z in zip(bounds, bounds[1:])):
                raise ValueError('AINB plugs in an unknown order')
            plugs = []
            for k, (c, first) in enumerate(infos):
                if first != sum(n for n, _ in infos[:k]):
                    raise ValueError('AINB plugs in an unknown order')
                plugs.append([b[bounds[j]:bounds[j + 1]] for j in range(first, first + c)])
            base, n = struct.unpack_from('<HH', entries[i], 0x24)
            if n and base + n > len(table):
                raise ValueError('AINB query outside the table')
            queries = [query_nodes[r] for r in table[base:base + n]]
            self.nodes.append(Node(entries[i], properties, inputs, outputs, plugs, queries))
        expected = [0]
        for node in self.nodes:
            base, n = struct.unpack_from('<HH', node.entry, 0x24)
            if n and base != expected[0]:
                raise ValueError('AINB query table in an unknown order')
            expected[0] += n
        if expected[0] != len(table):
            raise ValueError('AINB query table of unknown size')
        self._check_arrays(props_at, io_at)

    def _check_arrays(self, props_at, io_at):
        """Every entry of every array belongs to one node, in node order: the writer lays them out the same way."""
        for t in range(TYPES):
            n = sum(len(node.properties[t]) for node in self.nodes)
            if n * PROPERTY_SIZE != props_at[t + 1] - props_at[t]:
                raise ValueError('AINB properties shared between nodes')
            for k, sizes in ((2 * t, INPUT_SIZE[t]), (2 * t + 1, OUTPUT_SIZE[t])):
                part = 'inputs' if k % 2 == 0 else 'outputs'
                n = sum(len(getattr(node, part)[t]) for node in self.nodes)
                if n * sizes != io_at[k + 1] - io_at[k]:
                    raise ValueError('AINB parameters shared between nodes')

    # Strings

    def string(self, offset):
        return self.pool[offset:self.pool.index(0, offset)].decode()

    def intern(self, text):
        """The pool offset of text, added at the end when the pool has no such string."""
        raw = text.encode() + b'\0'
        at = 0
        while at < len(self.pool):
            end = self.pool.index(0, at)
            if self.pool[at:end + 1] == raw:
                return at
            at = end + 1
        at = len(self.pool)
        self.pool += raw
        return at

    def name(self, index):
        return self.string(_u32(self.nodes[index].entry, 8))

    @property
    def filename(self):
        return self.string(0)

    @filename.setter
    def filename(self, text):
        """Only to a name of the same length: the name is the pool's first string, and other strings follow it."""
        raw, old = text.encode(), self.filename
        if len(raw) != len(old.encode()):
            raise ValueError('a new AINB name must be as long as the old one')
        # Plugs without a name of their own point at the pool's start: they keep the old text.
        refs = [p for node in self.nodes for kind in node.plugs for p in kind if _u32(p, 4) == 0]
        if any(_u32(e, 0) == 0 for node in self.nodes for part in (node.properties, node.inputs, node.outputs)
               for kind in part for e in kind) or any(_u32(n.entry, 8) == 0 for n in self.nodes):
            raise ValueError('AINB parameter named like the file')
        if refs:
            copy = len(self.pool)
            self.pool += old.encode() + b'\0'
            for node in self.nodes:
                for kind in node.plugs:
                    kind[:] = [p[:4] + struct.pack('<I', copy) + p[8:] if _u32(p, 4) == 0 else p for p in kind]
        self.pool = raw + self.pool[len(raw):]

    # Writing

    def to_bytes(self):
        out = bytearray(self.header)
        out += self.commands
        nodes_at = len(out)
        count = len(self.nodes)
        out += bytes(NODE * count + GLOBAL)
        query_nodes = [i for i, n in enumerate(self.nodes) if n.flags & QUERY_FLAG]
        rank = {n: r for r, n in enumerate(query_nodes)}
        table, first_prop, first_in, first_out = [], [0] * TYPES, [0] * TYPES, [0] * TYPES
        for i, node in enumerate(self.nodes):
            entry = bytearray(node.entry)
            struct.pack_into('<h', entry, 2, i)
            struct.pack_into('<I', entry, 0x14, len(out))
            struct.pack_into('<HH', entry, 0x24, len(table) if node.queries else 0, len(node.queries))
            table += [rank[q] for q in node.queries]
            out[nodes_at + i * NODE:nodes_at + (i + 1) * NODE] = entry
            head = bytearray(BLOCK_HEAD)
            for t in range(TYPES):
                struct.pack_into('<2I', head, 8 * t, first_prop[t], len(node.properties[t]))
                struct.pack_into('<4I', head, 48 + 16 * t, first_in[t], len(node.inputs[t]),
                                 first_out[t], len(node.outputs[t]))
                first_prop[t] += len(node.properties[t])
                first_in[t] += len(node.inputs[t])
                first_out[t] += len(node.outputs[t])
            total = 0
            for k in range(PLUG_KINDS):
                head[144 + 2 * k], head[145 + 2 * k] = len(node.plugs[k]), total
                total += len(node.plugs[k])
            plugs = [p for kind in node.plugs for p in kind]
            if total > 255:
                raise ValueError('too many plugs on one node')
            at, table_bytes = len(out) + BLOCK_HEAD + 4 * total, b''
            for p in plugs:
                table_bytes += struct.pack('<I', at)
                at += len(p)
            out += head + table_bytes + b''.join(plugs)
        sections = {'global': nodes_at + count * NODE, 'properties': len(out)}
        out += bytes(4 * TYPES)
        for t in range(TYPES):
            struct.pack_into('<I', out, sections['properties'] + 4 * t, len(out))
            out += b''.join(p for node in self.nodes for p in node.properties[t])
        sections['parameters'] = len(out)
        out += bytes(8 * TYPES)
        for t in range(TYPES):
            for k, part in ((2 * t, 'inputs'), (2 * t + 1, 'outputs')):
                struct.pack_into('<I', out, sections['parameters'] + 4 * k, len(out))
                out += b''.join(p for node in self.nodes for p in getattr(node, part)[t])
        sections['list'] = len(out)
        out += self.list
        sections['queries'] = len(out)
        out += b''.join(struct.pack('<I', r) for r in table)
        tail = len(out)
        out += self.tail
        sections['strings'] = len(out)
        out += self.pool
        for f, name in SECTION_FIELDS.items():
            struct.pack_into('<I', out, f, sections[name])
        for f, rel in self.tail_fields.items():
            struct.pack_into('<I', out, f, tail + rel)
        struct.pack_into('<III', out, 0x0c, len(self.commands) // COMMAND, count, len(query_nodes))
        return bytes(out)

    # Changes

    def plug(self, node, kind, other, name):
        """Add a plug of kind from node to other, with the name of the input or output it serves."""
        self.nodes[node].plugs[kind].append(struct.pack('<iI', other, self.intern(name)))

    def input(self, node, kind, name):
        """The index in node's inputs of type kind of the one called name, or name itself when it is an index."""
        if isinstance(name, int):
            if not 0 <= name < len(self.nodes[node].inputs[kind]):
                raise ValueError(f'node {node} has no input {name}')
            return name
        found = [i for i, e in enumerate(self.nodes[node].inputs[kind]) if self.string(_u32(e, 0)) == name]
        if len(found) != 1:
            raise ValueError(f'node {node} has no single input {name}')
        return found[0]

    def link(self, node, kind, name, source, output):
        """Feed node's input from output of node source."""
        i = self.input(node, kind, name)
        entry = bytearray(self.nodes[node].inputs[kind][i])
        struct.pack_into('<hh', entry, 4, source, output)
        self.nodes[node].inputs[kind][i] = bytes(entry)

    def source(self, node, kind, name):
        """(node, output) that feeds node's input, (-1, 0) for none."""
        return struct.unpack_from('<hh', self.nodes[node].inputs[kind][self.input(node, kind, name)], 4)

    def default(self, node, kind, name):
        """The default of node's string or number input."""
        raw = _u32(self.nodes[node].inputs[kind][self.input(node, kind, name)], 12)
        return self.string(raw) if kind == STRING else raw

    def add_node(self, name, guid, *, queries=(), properties=(), inputs=()):
        """Append an action node; properties and inputs are (type, name, value[, (source, output)]). Returns its index."""
        index = len(self.nodes)
        entry = bytearray(NODE)
        struct.pack_into('<hh', entry, 0, 0, index)
        struct.pack_into('<II', entry, 8, self.intern(name), murmur3(name))
        entry[0x2c:0x3c] = guid
        props, ins = [[] for _ in range(TYPES)], [[] for _ in range(TYPES)]
        for t, key, value in properties:
            props[t].append(struct.pack('<III', self.intern(key), 0, self._value(t, value)))
        for t, key, value, *fed in inputs:
            source, output = fed[0] if fed else (-1, 0)
            ins[t].append(struct.pack('<IhhII', self.intern(key), source, output, 0 if fed else USES_DEFAULT,
                                      self._value(t, value)))
        self.nodes.append(Node(entry, props, ins, [[] for _ in range(TYPES)], [[] for _ in range(PLUG_KINDS)],
                               list(queries)))
        return index

    def _value(self, t, value):
        if t == STRING:
            return self.intern(value)
        if t in (INT, BOOL):
            return int(value) & 0xffffffff
        raise ValueError('only int, bool and string values')
