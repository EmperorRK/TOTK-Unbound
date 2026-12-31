"""Build a separate right-arm override from a player's ZGW mod.

    python tools/zgw_arm.py --zgw <mods>/ZGW --out build/arm [--rings] [--tattoos] [--relaxed-idle]

Use an empty output folder per variant. Load its romfs above ZGW. The optional
idle file takes precedence over other edits to Player_Zelda_Animation.
By default the hand uses ZGW's dye controller. Pass --romfs for a nonstandard
installation. Explicit --skin or --nail selects fixed colours instead.
Automatic dye sync requires the Python package ainb==0.2.19.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import struct

import numpy as np

import matl_index
import txtg
from coop.gamefiles import byml_read, byml_write, frame_dictionary, sarc_read, sarc_write
from zgw_face import Bfres, mc_compress, mc_decompress, _unzstd

HAND = "Model/Link.Link_RaulSkin_RightHand.bfres.mc"
UPPER = "Model/Armor_Default.Armor_Default_RaulSkin_Upper.bfres.mc"
IDLE = "Model/Player_Zelda_Animation.anim.bfres.zs"
MARKS = ("TexToGo/ZeldaV3_RaulSkin_Monyou_Emc.txtg", "TexToGo/ZeldaV3_RaulSkin_Monyou_Gn5.txtg")
NAILS = "ZGW_BodyNailRightUpper"
NAIL_NORMAL = "TexToGo/ZeldaV3_RaulSkinNailUpper_Nrm.txtg"
RING_TEXTURES = ("Link_RaulSkin_Ring_", "Link_RaulSkin_Ornaments_Time_")
RING_MARKS = "material-maps/zgw-rings.marks"
HAND_PACK = "Pack/Actor/PlayerRaulHand.pack.zs"
DYE = "ZGW_ArmorDye_Hands"
DYE_ANIM = f"Model/{DYE}.anim.bfres.zs"
HAND_AI = "AI/ZGW_Armor_Dye_Hands.root.ainb"
UPPER_AI = "AI/ZGW_Armor_Dye_Upper.root.ainb"


def unpack_actor(path, romfs):
    data = path.read_bytes()
    wanted = frame_dictionary(data)
    if not wanted:
        return sarc_read(_unzstd(data))
    archive = "Pack/ZsDic.pack.zs"
    if (romfs / archive).is_file():
        packed = (romfs / archive).read_bytes()
    else:
        if not (romfs / "index.json").is_file():
            raise ValueError("use --romfs to locate the game's romfs directory for dye sync")
        listing = json.loads((romfs / "index.json").read_text(encoding="utf-8"))
        entry = next((f for f in listing["files"] if f["path"] == archive), None)
        if entry is None:
            raise ValueError(f"{archive} not found in the game index")
        with (romfs / "romfs.bin").open("rb") as f:
            f.seek(entry["offset"])
            packed = f.read(entry["size"])
    for blob in sarc_read(_unzstd(packed)).values():
        if int.from_bytes(blob[4:8], "little") == wanted:
            try:
                from compression import zstd
            except ImportError:
                import zstandard as zstd
                decoder = zstd.ZstdDecompressor(dict_data=zstd.ZstdCompressionDict(blob))
                return sarc_read(decoder.decompress(data))
            return sarc_read(zstd.decompress(data, zstd_dict=zstd.ZstdDict(blob)))
    raise ValueError(f"missing game dictionary {wanted}")


def dye_animation(data):
    """Retarget the upper dye animation to the three independently hidden arm sections."""
    b = Bfres(_unzstd(data))
    r = b.u32(24)
    raw = bytearray(b.raw[:r])
    groups = list(relocation_groups(b))
    project = b.u64(32)
    if b.name(project) != "ZGW_ArmorDye_Upper.anim":
        raise ValueError("unexpected dye animation project")
    raw[project + 2:project + 2 + len(DYE)] = DYE.encode()
    names = []
    for section in "ABC":
        name = f"Mt_Upper_Skin_RaulSkin_{section}".encode()
        names.append(len(raw))
        raw.extend(struct.pack("<H", len(name)) + name + b"\0")
        raw.extend(bytes(-len(raw) % 8))
    first = b.u64(0x68)
    clips = {b.name(b.u64(p + 8)): p for p in range(first, first + b.u16(0xe4) * 112, 112)}
    if b.name(b.u64(b.u64(clips["ZGW_Nail_ftp"] + 40))) != "Mt_Upper_Nail":
        raise ValueError("unexpected ZGW nail track")
    for name in ("ZGW_Skin_ftp", "ZGW_Skin_Red_fsp"):
        clip = clips[name]
        start = b.u64(clip + 40)
        if b.u16(clip + 98) != 2 or b.name(b.u64(start + 64)) != "Mt_Upper_Skin_RaulSkin":
            raise ValueError("unexpected ZGW skin tracks")
        # Each bind index starts unbound. The new tracks share the same key data,
        # but their output indices must be distinct for the animation evaluator.
        struct.pack_into("<QQ", raw, clip + 32, len(raw), len(raw) + 8)
        raw.extend(b"\xff" * 6 + bytes(2))
        groups[0].append((len(raw), 3, 5, 3))
        for i, ptr in enumerate(names):
            pos = len(raw)
            raw.extend(b.raw[start + 64:start + 128])
            struct.pack_into("<Q", raw, pos, ptr)
            for offset in (40, 42, 44, 46, 48):
                index = b.u16(start + 64 + offset)
                if index != 0xffff:
                    struct.pack_into("<H", raw, pos + offset, index * i)
        struct.pack_into("<H", raw, clip + 98, 3)
        for offset in (100, 102, 104):
            struct.pack_into("<H", raw, clip + offset, b.u16(clip + offset) // 2 * 3)
    end = len(raw)
    raw.extend(bytes(-end % 256))
    new_r = len(raw)
    raw.extend(b.raw[r:r + 136])
    struct.pack_into("<I", raw, 24, new_r)
    struct.pack_into("<I", raw, new_r + 4, new_r)
    struct.pack_into("<Q", raw, b.u64(0xd0) - 12, new_r - (b.u64(0xd0) - 20))
    for i, group in enumerate(groups):
        struct.pack_into("<4I", raw, new_r + 24 + i * 24, end if i else 0, 0 if i else end,
                         (len(raw) - new_r - 136) // 8, len(group))
        for entry in group:
            raw.extend(struct.pack("<IHBB", *entry))
    struct.pack_into("<I", raw, 28, len(raw))
    return txtg._zstd_compress(bytes(raw), 12)


def hand_controller(src):
    """Follow the current upper family without running the shop's input handlers twice."""
    try:
        import ainb
    except ImportError as exc:
        raise ValueError("install ainb==0.2.19 for automatic dye sync") from exc
    ainb.set_tears_of_the_kingdom()
    graph = ainb.AINB.from_binary((src / UPPER_AI).read_bytes()).as_dict()
    nodes = graph["Nodes"]
    if (len(nodes) != 200 or nodes[3]["Name"] != "QueryGenericGetActorName"
            or nodes[12]["Queries"] != [3, 65]
            or nodes[107]["Parameters"]["Inputs"]["String"][0]["Default Value"] != "CurrentUpper"
            or [p["Node Index"] for p in nodes[21]["Plugs"]["Child"]] != [10, 29, 30, 61, 153]):
        raise ValueError("unexpected ZGW upper dye graph")
    graph["Filename"] = Path(HAND_AI).stem
    # The original family lookup uses the actor's own name, which on the hand
    # would always be PlayerRaulHand. Use the existing CurrentUpper query.
    nodes[12]["Queries"] = [107, 65]
    nodes[12]["Parameters"]["Inputs"]["String"][0].update({"Node Index": 107, "Output Index": 0})
    nodes[107]["Plugs"]["Generic"].append({"Node Index": 12, "Name": "Value"})
    nodes[3]["Plugs"] = {}
    children = nodes[21]["Plugs"]["Child"]
    children[:] = [p for p in children if p["Node Index"] in (10, 61)]
    return ainb.AINB.from_dict(graph).to_binary()


def upper_controller(data):
    """Keep ZGW's transient CurrentUpper field populated outside the dye shop."""
    import ainb
    graph = ainb.AINB.from_binary(data).as_dict()
    nodes = graph["Nodes"]
    index = len(nodes)
    if (index not in (200, 201) or nodes[3]["Name"] != "QueryGenericGetActorName"
            or nodes[21]["Node Type"] != "Element_Simultaneous"):
        raise ValueError("unexpected upper actor graph")
    # The equipped actor resolves upgrades to the base family. The inventory
    # name includes the upgrade level and has no corresponding dye record.
    inputs = {
        "Int": [{"Name": "GameDataIndex", "Default Value": -1, "Node Index": -1,
                 "Output Index": 0, "Flags": ["Uses Default"]}],
        "String": [
            {"Name": "GameDataFullName", "Default Value": "ZGW.ArmorDye.State.CurrentUpper",
             "Node Index": -1, "Output Index": 0, "Flags": ["Uses Default"]},
            {"Name": "Value", "Default Value": "", "Node Index": 3, "Output Index": 1, "Flags": []},
        ],
    }
    nodes.append({
        "Node Type": "UserDefined", "Node Index": index, "Name": "OneShotSetNonStructGameDataString64",
        "GUID": "af2bd759-7158-4602-9f48-58dca35a9c87", "Flags": [], "Queries": [3], "Attachments": [],
        "Properties": {"Bool": [{"Name": "ExecuteEveryFrame", "Default Value": True, "Flags": []}]},
        "Parameters": {"Inputs": inputs, "Outputs": {}}, "XLink Actions": [],
        "Plugs": {"String": [{"Node Index": 3, "Name": "Value"}]},
    })
    nodes[3]["Plugs"]["Generic"].append({"Node Index": index, "Name": "ActorName"})
    nodes[21]["Plugs"]["Child"].append({"Node Index": index, "Name": ""})
    return ainb.AINB.from_dict(graph).to_binary()


def sync_dyes(src, romfs):
    """Run ZGW's upper-body dye graph on the hand, with its own material bindings."""
    hand = unpack_actor(src / HAND_PACK, romfs)
    upper = unpack_actor(src / "Pack/Actor/Armor_Default_Upper.pack.zs", romfs)
    actor = "Actor/PlayerRaulHand.engine__actor__ActorParam.bgyml"
    params = byml_read(hand[actor])
    refs = params["Components"]
    donor = byml_read(upper["Actor/Armor_Default_Upper.engine__actor__ActorParam.bgyml"])["Components"]
    if donor["ASRef"] != "?AS/ZGW_ArmorDye_Upper.root.asb":
        raise ValueError("the installed ZGW upper actor uses an unknown dye controller")
    refs["ASRef"] = donor["ASRef"]
    hand[refs["ASInfoRef"][1:]] = upper[donor["ASInfoRef"][1:]]
    ai = byml_read(upper[donor["AIInfoRef"][1:]])
    ai["RootAIRef"] = "Work/AI/Root/" + Path(HAND_AI).stem + ".ain"
    hand[refs["AIInfoRef"][1:]] = byml_write(ai)
    resource = refs["AnimationRef"].removeprefix("?")
    anim = byml_read(hand[resource])
    anim["AnimationResources"].append({"ModelProjectName": DYE})
    hand[resource] = byml_write(anim)
    hand[actor] = byml_write(params)
    files = {HAND_PACK: txtg._zstd_compress(sarc_write(hand), 12), HAND_AI: hand_controller(src),
             DYE_ANIM: dye_animation((src / "Model/ZGW_ArmorDye_Upper.anim.bfres.zs").read_bytes())}
    for path in (UPPER_AI, "AI/Armor_SlimeGirl_Upper.root.ainb"):
        if (src / path).is_file():
            files[path] = upper_controller((src / path).read_bytes())
    return files


def vertices(b, shape):
    """Strided views into ZGW's first vertex stream. Leave the colour stream alone."""
    fv = b.u64(shape + 16)
    start = b.pool + b.u32(fv + 72)
    stride = b.u32(b.u64(fv + 56))
    count = b.u32(fv + 80)
    formats = {0x1805: ("<f4", 3), 0x1705: ("<f4", 2), 0x1903: ("<u4", 4), 0x1905: ("<f4", 4)}
    result = {}
    for i in range(b.u8(fv + 76)):
        e = b.u64(fv + 8) + i * 16
        if b.u16(e + 14):
            continue
        name = b.name(b.u64(e))
        dtype, width = formats[b.u16(e + 8)]
        offset = b.u16(e + 12)
        if offset + 4 * width > stride:
            raise ValueError(f"{name} crosses a vertex boundary")
        result[name] = np.ndarray((count, width), dtype, b.raw, start + offset, (stride, 4))
    return result


def meshes(b, shape):
    for i in range(b.u8(shape + 0x5b)):
        mesh = b.u64(shape + 24) + 56 * i
        count = b.u32(mesh + 44)
        if (b.u32(mesh + 36), b.u32(mesh + 40), b.u32(mesh + 48)) != (3, 1, 0) or count % 3:
            raise ValueError("expected unbased 16-bit triangle indices")
        yield np.frombuffer(b.raw, "<u2", count, b.pool + b.u32(mesh + 32)).reshape(-1, 3)


def mirrored_indices(right, left):
    """The colour UVs identify both sides even at seams and across the three arm pieces."""
    uv = right["_u0"]
    candidates = np.flatnonzero(left["_p0"][:, 0] > 0)
    other = left["_u0"][candidates].copy()
    other[:, 0] = 1 - other[:, 0]
    # Look up rows with the same V first, then test both coordinates at float precision.
    order = np.argsort(other[:, 1])
    v = other[order, 1]
    lo = np.searchsorted(v, uv[:, 1] - 1e-6)
    hi = np.searchsorted(v, uv[:, 1] + 1e-6)
    indices = []
    for point, a, z in zip(uv, lo, hi):
        rows = order[a:z]
        match = rows[np.abs(other[rows, 0] - point[0]) < 1e-6]
        if len(match) != 1:
            raise ValueError("cannot identify a unique opposite arm vertex")
        indices.append(candidates[match[0]])
    if len(set(indices)) != len(uv):
        raise ValueError("mirrored arm would collapse vertices")
    return np.array(indices)


def mirror_geometry(dst, src, rows, flip_u):
    for key in ("_p0", "_n0", "_t0", "_b0"):
        data = src[key][rows].copy()
        data[:, 0] *= -1
        # ZGW stores the same U derivative in both tangent slots.
        if flip_u and key in ("_t0", "_b0"):
            data *= -1
        dst[key][:] = data


def palette(b):
    sk = b.raw.index(b"FSKL")
    bones = b.u64(sk + 16)
    return [b.name(b.u64(bones + 88 * b.u16(b.u64(sk + 24) + 2 * i))) for i in range(b.u16(sk + 58))]


def restore_nails(hand, upper, shape, donor):
    dst, src = vertices(hand, shape), vertices(upper, donor)
    if len(dst["_p0"]) != len(src["_p0"]):
        raise ValueError("the two nail meshes differ in size")
    mirror_geometry(dst, src, slice(None), False)
    for key in ("_u0", "_u1", "_u2", "_w0"):
        dst[key][:] = src[key]
    left, right = palette(upper), palette(hand)
    for index in np.unique(src["_i0"]):
        bone = left[index]
        dst["_i0"][src["_i0"] == index] = right.index(bone.removesuffix("_L") + "_R" if bone.endswith("_L") else bone)
    # Vertex order differs between hands. Reverse winding after reflection.
    triangles = next(meshes(upper, donor))
    for lod in meshes(hand, shape):
        if lod.shape != triangles.shape or triangles.max() >= len(dst["_p0"]):
            raise ValueError("incompatible nail triangles")
        lod[:] = triangles[:, ::-1]


def relocation_groups(b):
    """BFRES v10 relocation entries are grouped by the section their pointers target."""
    r = b.u32(24)
    if b.raw[r:r+4] != b"_RLT" or b.u32(r + 8) != 5:
        raise ValueError("unexpected BFRES relocation table")
    for i in range(5):
        first, count = struct.unpack_from("<II", b.raw, r + 32 + 24 * i)
        yield [struct.unpack_from("<IHBB", b.raw, r + 136 + 8 * j) for j in range(first, first + count)]


def pointers(entries):
    for base, count, run, gap in entries:
        for i in range(count):
            for j in range(run):
                yield base + 8 * (i * (run + gap) + j)


def material_dictionary(raw, at, names):
    """Rebuild the BFRES Patricia tree in material order. Bit 0 is the last byte's low bit."""
    numbers = [0] + [int.from_bytes(name.encode("ascii"), "big") for name, ptr in names]
    bits, children = [-1], [[0, 0]]
    for i, value in enumerate(numbers[1:], 1):
        def locate(limit):
            parent, node = 0, children[0][0]
            while bits[parent] < bits[node] < limit:
                parent, node = node, children[node][value >> bits[node] & 1]
            return parent, node

        diff = value ^ numbers[locate(float("inf"))[1]]
        if not diff:
            raise ValueError("duplicate material name")
        bit = (diff & -diff).bit_length() - 1
        parent, node = locate(bit)
        side = value >> bits[parent] & 1 if parent else 0
        children[parent][side] = i
        bits.append(bit)
        children.append([node, node])
        children[i][value >> bit & 1] = i
    for i, bit in enumerate(bits):
        pos = at + 8 + 16 * i
        struct.pack_into("<iHH", raw, pos, bit, *children[i])
        if i:
            struct.pack_into("<Q", raw, pos + 8, names[i - 1][1])


def nail_material(hand, upper, nails, skin, nail):
    """Reuse a hidden band material slot for the upper model's nail shader.

    Its sampler dictionaries, shader options and strings are interlinked. Bring
    the donor material section over as a unit and relocate its internal pointers.
    The hand's original vertex and index streams stay together and pool-relative.
    """
    model = hand.raw.index(b"FMDL")
    table = hand.u64(model + 56)
    names = [(hand.name(hand.u64(p + 8)), hand.u64(p + 8))
             for p in range(table, table + 176 * hand.u16(model + 108), 176)]
    slot = [name for name, _ in names].index("Mt_Monyou_Ring_Wind")
    target = table + 176 * slot
    donor = upper.u64(upper.raw.index(b"FMDL") + 56) + 176 * upper.u16(dict(upper.shapes())["ZGW_BodyNailLeftUpper"] + 82)
    if upper.name(upper.u64(donor + 8)) != "Mt_Upper_Nail":
        raise ValueError("missing ZGW nail material")
    start = upper.u64(upper.raw.index(b"FMDL") + 72)
    end = upper.u32(upper.u32(24) + 28)
    shift = hand.pool - start
    block = upper.raw[start:end]
    # Keep texture names local to this model. A two-digit dye index may
    # outgrow the original string, so append it before aligning the pool.
    colours = {}
    for stem, index in (("ZeldaV3_RaulSkin_Alb", skin), ("ZeldaV3_RaulSkinNailUpper_Alb", nail)):
        if index:
            encoded = f"{stem}.{index}".encode("ascii")
            colours[stem + ".0"] = hand.pool + len(block)
            block += struct.pack("<H", len(encoded)) + encoded + b"\0"
            block += bytes(len(block) % 2)
    metadata_end = hand.pool + len(block)
    block += bytes(-len(block) % 4096)
    raw = hand.raw[:hand.pool] + block + hand.raw[hand.pool:]
    raw[target:target+176] = upper.raw[donor:donor+176]
    groups = list(relocation_groups(hand))
    extra = [(p + shift, n, run, gap) for p, n, run, gap in next(relocation_groups(upper)) if p >= start]
    for p in pointers(groups[0] + extra):
        if target <= p < target + 176 or p >= hand.pool:
            value = struct.unpack_from("<Q", raw, p)[0]
            if value:
                if not start <= value < end:
                    raise ValueError("nail material depends on data outside the donor section")
                struct.pack_into("<Q", raw, p, value + shift)
    struct.pack_into("<H", raw, target + 160, slot)
    for name, shape in hand.shapes():
        if hand.u16(shape + 82) == slot:
            if not name.startswith("Upper_Monyou__"):
                raise ValueError("nail slot still in use")
            struct.pack_into("<H", raw, shape + 82, slot - 1)
    struct.pack_into("<H", raw, nails + 82, slot)
    names[slot] = ("Mt_Upper_Nail", upper.u64(donor + 8) + shift)
    material_dictionary(raw, hand.u64(model + 64), names)
    if colours:
        model_data = Bfres(raw)
        used = set()
        for i in range(len(names)):
            mat = table + 176 * i
            for j in range(model_data.u8(mat + 163)):
                ref = model_data.u64(mat + 32) + 8 * j
                texture = model_data.name(model_data.u64(ref))
                if texture in colours:
                    struct.pack_into("<Q", raw, ref, colours[texture])
                    used.add(texture)
        if used != colours.keys():
            raise ValueError("missing ZGW skin or nail texture reference")
    groups[0].extend(extra)
    r = hand.u32(24) + len(block)
    struct.pack_into("<I", raw, 24, r)
    struct.pack_into("<I", raw, r + 4, r)
    struct.pack_into("<Q", raw, hand.u64(0xd0) - 12, r - (hand.u64(0xd0) - 20))
    entries = bytearray()
    for i, group in enumerate(groups):
        section = r + 24 + i * 24
        if i == 0:
            struct.pack_into("<I", raw, section + 4, metadata_end)
        else:
            struct.pack_into("<I", raw, section, hand.u32(hand.u32(24) + 24 + i * 24) + len(block))
            for p in pointers(group):
                if hand.u64(p):
                    struct.pack_into("<Q", raw, p, hand.u64(p) + len(block))
        struct.pack_into("<II", raw, section + 8, len(entries) // 8, len(group))
        for entry in group:
            entries.extend(struct.pack("<IHBB", *entry))
    raw[r + 136:] = entries
    struct.pack_into("<I", raw, 28, len(raw))
    return bytes(raw)


def fit_rings(hand, shapes, fingers, old_positions):
    """Fit each rigid band in its finger bone's local YZ plane.

    Estimate the change of radius and centre from skin displacement along
    the old normals. Keep the band's width along X and its attachment bone.
    """
    sk = hand.raw.index(b"FSKL")
    indices = hand.u64(sk + 24)
    smooth = [hand.u16(indices + 2 * i) for i in range(hand.u16(sk + 58))]
    for name, shape in shapes.items():
        if not name.startswith("Ring_"):
            continue
        ring = vertices(hand, shape)
        bone = np.unique(ring["_i0"][:, 0])
        if len(bone) != 1 or bone[0] >= len(smooth) + hand.u16(sk + 60):
            raise ValueError(f"{name} needs a single ring bone")
        index = smooth.index(hand.u16(indices + 2 * int(bone[0])))
        inv_bind = np.frombuffer(hand.raw, "<f4", 12, hand.u64(sk + 32) + 48 * index).reshape(3, 4)
        rotation = inv_bind[:, :3].T
        local = old_positions @ rotation + inv_bind[:, 3]
        pos = ring["_p0"]
        near = np.abs(local[:, 0] - np.median(pos[:, 0])) < 0.014
        near &= np.any((fingers["_i0"] == index) & (fingers["_w0"] > 0.15), axis=1)
        normal = fingers["_n0"][near] @ rotation
        delta = (fingers["_p0"][near] - old_positions[near]) @ rotation
        radial = (normal[:, 1:] * local[near, 1:]).sum(axis=1)
        fit, _, rank, _ = np.linalg.lstsq(np.column_stack((normal[:, 1:], radial)),
                                          (normal * delta).sum(axis=1), rcond=None)
        scale = 1 + fit[2]
        if rank != 3 or not 0.8 < scale < 1.35 or np.linalg.norm(fit[:2]) > 0.005:
            raise ValueError(f"unreliable ring fit for {name}")
        pos[:, 1:] = pos[:, 1:] * scale + fit[:2]
        # A rigid ring has one local box per mesh and submesh, plus one sphere.
        boxes, sphere = hand.u64(shape + 56), hand.u64(shape + 64)
        lods = hand.u8(shape + 0x5b)
        if sphere - boxes != 48 * lods or any(hand.u16(hand.u64(shape + 24) + 56*i + 52) != 1
                                              for i in range(lods)):
            raise ValueError(f"unexpected bounds for {name}")
        bounds = np.frombuffer(hand.raw, "<f4", 12 * lods, boxes).reshape(-1, 6)
        low, high = pos.min(axis=0), pos.max(axis=0)
        bounds[:, :3] = (high + low) / 2
        bounds[:, 3:] = (high - low) / 2 + 1e-6
        ball = np.frombuffer(hand.raw, "<f4", 4, sphere)
        ball[3] = max(ball[3], np.linalg.norm(pos - ball[:3], axis=1).max())
        for key in ("_n0", "_t0", "_b0"):
            vec = ring[key]
            vec[:, 1:] *= 1 / scale if key == "_n0" else scale
            vec /= np.maximum(np.linalg.norm(vec, axis=1, keepdims=True), 1e-12)


def join_shoulder(arm, body, triangles):
    """Share the torso's shading basis at the cut, including split UV vertices."""
    shoulder = {tuple(body["_u0"][i]): i for i in np.unique(triangles)}
    pairs = [(i, shoulder[tuple(uv)]) for i, uv in enumerate(arm["_u0"]) if tuple(uv) in shoulder]
    if len(pairs) != 33:
        raise ValueError("unexpected ZGW shoulder boundary")
    dst, src = np.array(pairs).T
    if not np.allclose(arm["_p0"][dst], body["_p0"][src], atol=1e-6, rtol=0):
        raise ValueError("shoulder UVs do not identify coincident vertices")
    for key in ("_p0", "_n0", "_t0", "_b0"):
        arm[key][dst] = body[key][src]


def restore(hand_data, upper_data, rings, skin=0, nail=0, tattoos=False):
    hand = Bfres(bytearray(mc_decompress(hand_data)))
    upper = Bfres(mc_decompress(upper_data))
    shapes = dict(hand.shapes())
    source = dict(upper.shapes())
    left = vertices(upper, source["ZGW_Body_v5_7_2"])
    bands = [k for k in shapes if k.startswith("Upper_Monyou__")]
    jewellery = [k for k in shapes if k.startswith(("Ring_", "Ornaments_Time__"))]
    if len(bands) != 9 or len(jewellery) != 6:
        raise ValueError("unrecognised ZGW hand ornaments")
    for name in bands + ([] if rings else jewellery):
        for triangles in meshes(hand, shapes[name]):
            triangles.fill(0)
    for part in (2, 3, 4):
        arm = vertices(hand, shapes[f"ZGW_Body_v5_7_1_{part}"])
        rows = mirrored_indices(arm, left)
        # Keep the right-side colour layout, skin weights and bone indices.
        old = arm["_p0"].copy()
        mirror_geometry(arm, left, rows, True)
        if part == 2 and rings:
            fit_rings(hand, shapes, arm, old)
        if part == 4:
            join_shoulder(arm, left, next(meshes(upper, source["ZGW_Body_v5_7_2"])))
        if tattoos:
            # Avoid the original arm markings while retaining the shoulder tattoo.
            for key in ("_u1", "_u2"):
                arm[key][:] = left[key][rows]
    nails = shapes[NAILS]
    restore_nails(hand, upper, nails, source["ZGW_BodyNailLeftUpper"])
    return mc_compress(nail_material(hand, upper, nails, skin, nail))


def unmarked(data):
    """Write transparent black constant blocks in each map's own format."""
    t = txtg.Txtg.parse(data)
    kind, block = t.kind
    if kind == "astc":  # LDR void-extent block covering the entire footprint
        empty = bytes.fromhex("fc fd ff ff ff ff ff ff") + bytes(8)
    elif kind == "bc7":  # mode 6 with both RGBA endpoints zero
        empty = b"\x40" + bytes(15)
    else:
        raise ValueError(f"unknown marking texture format {kind}")
    for surface in t.surfaces:
        if len(surface.swizzled) % block.size:
            raise ValueError("incomplete texture block")
        surface.swizzled = empty * (len(surface.swizzled) // block.size)
    return t.serialize()


def idle_tracks(b):
    """Find the normal standing clip by name in ZGW's skeletal animation array."""
    if b.raw[8:12] != b"\0\0\x0a\0":
        raise ValueError("expected BFRES v10")
    for i in range(b.u16(0xe2)):
        clip = b.u64(0x58) + 80 * i
        if b.raw[clip:clip+4] != b"FSKA":
            raise ValueError("unexpected skeletal animation layout")
        if b.name(b.u64(clip + 8)) == "Nml_Wait":
            start = b.u64(clip + 40)
            return {b.name(b.u64(p)): p for p in range(start, start + b.u16(clip + 76) * 56, 56)}
    raise ValueError("ZGW standing idle not found")


def rotations(b, track):
    start = b.u64(track + 8)
    return {b.u32(p + 20): p for p in range(start, start + 48 * b.u8(track + 46), 48)
            if b.u32(p + 20) in (32, 36, 40)}


def relaxed_idle(data):
    """Both hands use the same local rotation axes and opposite translations.

    Share the left rotation curves' key and frame arrays via existing relocation
    slots. Keep right-only channels, bind transforms and every other clip intact.
    """
    b = Bfres(bytearray(_unzstd(data)))
    tracks = idle_tracks(b)
    names = ["Wrist", "Wrist_Assist"] + [f"Finger_{f}_{i}" for f in "ABCDE" for i in range(1, 4)]
    for name in names:
        left, right = (rotations(b, tracks[name + side]) for side in ("_L", "_R"))
        if not (left.keys() & right.keys()):
            raise ValueError(f"no corresponding rotation for {name}")
        for axis in left.keys() & right.keys():
            src, dst = left[axis], right[axis]
            if b.u16(src + 16) != 0 or b.u16(dst + 16) != 0:
                raise ValueError("expected cubic float rotation keys")
            b.raw[dst:dst+48] = b.raw[src:src+48]
    return txtg._zstd_compress(bytes(b.raw), 12)


def smooth_nails(data):
    """Keep the rim and broad curvature on both hands while softening fine ridges."""
    from zgw_skin import mips_normal, soften_nails

    texture = txtg.Txtg.parse(data)
    if texture.kind[0] != "bc5":
        raise ValueError("expected a BC5 nail normal map")
    levels = mips_normal(soften_nails(txtg.decode(texture), detail=0.05))
    texture.replace([txtg.encode(texture, level) for level in levels])
    return texture.serialize()


def build(zgw, out, *, rings=False, tattoos=False, idle=False, skin=None, nail=None, romfs=None):
    src = zgw / "romfs"
    sync = skin is None and nail is None
    skin, nail = skin or 0, nail or 0
    if out.exists() and any(out.iterdir()):
        raise ValueError("choose a new or empty output folder so old overrides cannot stay active")
    for stem, index in (("ZeldaV3_RaulSkin_Alb", skin), ("ZeldaV3_RaulSkinNailUpper_Alb", nail)):
        if not (src / "TexToGo" / f"{stem}.{index}.txtg").is_file():
            raise ValueError(f"ZGW has no {stem} colour {index}")
    files = {HAND: restore((src / HAND).read_bytes(), (src / UPPER).read_bytes(), rings, skin, nail, tattoos)}
    files[NAIL_NORMAL] = smooth_nails((src / NAIL_NORMAL).read_bytes())
    if sync:
        files.update(sync_dyes(src, romfs or zgw.parent.parent / "romfs"))
    if not tattoos:
        for name in MARKS:
            files[name] = unmarked((src / name).read_bytes())
    if idle:
        files[IDLE] = relaxed_idle((src / IDLE).read_bytes())
    for name, data in files.items():
        path = out / "romfs" / name
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("xb") as f:
            f.write(data)
    if rings:
        path = out / RING_MARKS
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("x", encoding="utf-8", newline="\n") as f:
            f.write(ring_marks(src / "TexToGo"))
    return len(files) + rings


def ring_marks(textures):
    """The material layer's list naming the ring textures: the arm is drawn in the class of held items, and the mark
    tells its rings from a weapon (runtime/shaders/character.glsl). Every texture a ring samples is listed, so another
    mod that replaces one of them (a texture pack's normal maps) leaves the others to name the draw."""
    lines = ["# ZGW's rings on the restored right arm are part of Zelda (tools/zgw_arm.py)."]
    for path in sorted(textures.glob("*.txtg")):
        got = path.name.startswith(RING_TEXTURES) and matl_index.content_id(path.read_bytes())
        if got:
            lines.append(f"{got[0]:016x} character 0   # {path.stem}")
    if len(lines) == 1:
        raise ValueError("ZGW has no ring textures")
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--zgw", required=True, type=Path, help="ZGW folder containing romfs")
    parser.add_argument("--out", required=True, type=Path, help="new or empty mod folder")
    parser.add_argument("--romfs", type=Path, help="game romfs folder (default next to mods)")
    parser.add_argument("--skin", type=int, help="disable sync and use a fixed skin texture index")
    parser.add_argument("--nail", type=int, help="disable sync and use a fixed nail texture index")
    parser.add_argument("--rings", action=argparse.BooleanOptionalAction, default=False,
                        help="keep the five rings and time ornament (default off)")
    parser.add_argument("--tattoos", action=argparse.BooleanOptionalAction, default=False,
                        help="keep ZGW's shoulder markings (default off)")
    parser.add_argument("--relaxed-idle", dest="idle", action=argparse.BooleanOptionalAction, default=False,
                        help="match right wrist and fingers to the left when standing still (default off)")
    try:
        print(f"{build(**vars(parser.parse_args()))} files written")
    except (KeyError, ValueError, OSError, struct.error) as error:
        parser.error(str(error))
