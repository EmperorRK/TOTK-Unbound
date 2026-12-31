"""Check all right-arm options offline. Pass the player's ZGW mod folder as the only argument."""
import itertools
from pathlib import Path
import struct
import sys
import tempfile

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import zgw_arm as arm


def check_model(original, upper, data, rings, skin, nail, tattoos):
    b = arm.Bfres(arm.mc_decompress(data))
    assert b.u32(28) == len(b.raw)
    for i, group in enumerate(arm.relocation_groups(b)):
        base, size = struct.unpack_from("<II", b.raw, b.u32(24) + 24 + 24 * i)
        for p in arm.pointers(group):
            assert not b.u64(p) or base <= b.u64(p) <= base + size, (i, p, b.u64(p))
    model = b.raw.index(b"FMDL")
    table, dictionary = b.u64(model + 56), b.u64(model + 64)
    textures = []
    for i in range(b.u16(model + 108)):
        material = table + 176 * i
        textures.extend(b.name(b.u64(b.u64(material + 32) + j * 8)) for j in range(b.u8(material + 163)))
        ptr = b.u64(table + i * 176 + 8)
        value = int.from_bytes(b.name(ptr).encode(), "big")
        prev, node = -1, b.u16(dictionary + 12)
        while True:
            p = dictionary + 8 + node * 16
            bit = struct.unpack_from("<i", b.raw, p)[0]
            if bit <= prev:
                break
            prev, node = bit, b.u16(p + 4 + 2 * ((value >> bit) & 1))
        assert node == i + 1 and b.u64(p + 8) == ptr
    assert textures.count(f"ZeldaV3_RaulSkin_Alb.{skin}") == 3
    assert textures.count(f"ZeldaV3_RaulSkinNailUpper_Alb.{nail}") == 1
    original_shapes = dict(original.shapes())
    donor = dict(upper.shapes())
    left = arm.vertices(upper, donor["ZGW_Body_v5_7_2"])
    for name, shape in b.shapes():
        old = original_shapes[name]
        attrs = arm.vertices(b, shape)
        lods = list(arm.meshes(b, shape))
        assert len(lods) == 3
        for tri, before in zip(lods, arm.meshes(original, old)):
            assert tri.max() < len(attrs["_p0"])
            if name.startswith("Upper_Monyou__") or (not rings and name.startswith(("Ring_", "Ornaments_Time"))):
                assert not tri.any()
            elif name != arm.NAILS:
                np.testing.assert_array_equal(tri, before)
        if name == arm.NAILS:
            assert b.name(b.u64(table + 176 * b.u16(shape + 82) + 8)) == "Mt_Upper_Nail"
            nail = donor["ZGW_BodyNailLeftUpper"]
            mirrored = arm.vertices(upper, nail)["_p0"] * [-1, 1, 1]
            np.testing.assert_array_equal(attrs["_p0"], mirrored)
            for tri in lods:
                np.testing.assert_array_equal(tri, next(arm.meshes(upper, nail))[:, ::-1])
        elif rings and name.startswith("Ring_"):
            pos = attrs["_p0"]
            old_pos = arm.vertices(original, old)["_p0"]
            np.testing.assert_array_equal(pos[:, 0], old_pos[:, 0])
            assert not np.array_equal(pos[:, 1:], old_pos[:, 1:])
            boxes = np.frombuffer(b.raw, "<f4", 36, b.u64(shape + 56)).reshape(-1, 6)
            for box in boxes:
                assert (np.abs(pos - box[:3]) <= box[3:]).all()
            sphere = np.frombuffer(b.raw, "<f4", 4, b.u64(shape + 64))
            assert np.linalg.norm(pos - sphere[:3], axis=1).max() <= sphere[3]
        elif name.startswith("ZGW_Body_"):
            rows = arm.mirrored_indices(attrs, left)
            np.testing.assert_array_equal(attrs["_p0"], left["_p0"][rows] * [-1, 1, 1])
            for k, buf in arm.vertices(original, old).items():
                if k.startswith(("_w", "_i", "_u0")):
                    np.testing.assert_array_equal(attrs[k], buf)
            for k in ("_u1", "_u2"):
                expected = left[k][rows] if tattoos else arm.vertices(original, old)[k]
                np.testing.assert_array_equal(attrs[k], expected)
            if name.endswith("_4"):
                used = np.unique(next(arm.meshes(upper, donor["ZGW_Body_v5_7_2"])))
                rim = {tuple(left["_u0"][i]): i for i in used}
                shared = [(i, rim[tuple(t)]) for i, t in enumerate(attrs["_u0"]) if tuple(t) in rim]
                assert len(shared) == 33
                dst, src = np.array(shared).T
                for k in ("_p0", "_n0", "_t0", "_b0", "_w0", "_w1"):
                    np.testing.assert_array_equal(attrs[k][dst], left[k][src])
                # Bone indices are local to each model. Match the names for every
                # weighted influence so the boundary also stays joined in motion.
                for k, weight in (("_i0", "_w0"), ("_i1", "_w1")):
                    active = attrs[weight][dst] > 0
                    np.testing.assert_array_equal(
                        np.asarray(arm.palette(b))[attrs[k][dst][active]],
                        np.asarray(arm.palette(upper))[left[k][src][active]])


def check_idle(src, dst):
    before = arm.Bfres(arm._unzstd(src))
    after = arm.Bfres(bytearray(arm._unzstd(dst)))
    tracks = arm.idle_tracks(before)
    changed = set()
    for name, p in tracks.items():
        if name.endswith("_R") and name.startswith(("Wrist", "Finger_")):
            left = arm.rotations(before, tracks[name[:-1] + "L"])
            for axis, pos in arm.rotations(before, p).items():
                if axis in left:
                    assert after.raw[pos:pos+48] == before.raw[left[axis]:left[axis]+48]
                    if before.raw[pos:pos+48] != after.raw[pos:pos+48]:
                        changed.add(name)
                    after.raw[pos:pos+48] = before.raw[pos:pos+48]
    assert len(changed) == 17 and before.raw == after.raw


def check_dyes(dest):
    pack = arm.sarc_read(arm._unzstd((dest / arm.HAND_PACK).read_bytes()))
    refs = arm.byml_read(pack["Actor/PlayerRaulHand.engine__actor__ActorParam.bgyml"])["Components"]
    assert refs["ASRef"] == "?AS/ZGW_ArmorDye_Upper.root.asb"
    ai = arm.byml_read(pack[refs["AIInfoRef"][1:]])
    assert ai["RootAIRef"].endswith("/ZGW_Armor_Dye_Hands.root.ain")
    import ainb
    nodes = ainb.AINB.from_binary((dest / arm.HAND_AI).read_bytes()).as_dict()["Nodes"]
    lookup = nodes[12]["Parameters"]["Inputs"]["String"][0]
    assert lookup["Output Index"] == 0
    assert nodes[lookup["Node Index"]]["Parameters"]["Inputs"]["String"][0]["Default Value"] == "CurrentUpper"
    pending = [0]
    seen = set()
    while pending:
        index = pending.pop()
        if index in seen:
            continue
        seen.add(index)
        node = nodes[index]
        assert "SetGameData" not in node["Name"]
        pending.extend(child["Node Index"] for child in node["Plugs"].get("Child", []))
    assert {6, 150} <= seen
    for path in (dest / "AI").glob("*Upper.root.ainb"):
        upper = ainb.AINB.from_binary(path.read_bytes()).as_dict()["Nodes"]
        writer = upper[upper[21]["Plugs"]["Child"][-1]["Node Index"]]
        assert writer["Name"] == "OneShotSetNonStructGameDataString64"
        target, value = writer["Parameters"]["Inputs"]["String"]
        assert target["Default Value"] == "ZGW.ArmorDye.State.CurrentUpper"
        source = upper[value["Node Index"]]["Parameters"]["Outputs"]["String"]
        assert source[value["Output Index"]]["Name"] == "ActorName"
    assert (dest / arm.UPPER_AI).is_file()
    resources = arm.byml_read(pack[refs["AnimationRef"][1:]])["AnimationResources"]
    projects = [item["ModelProjectName"] for item in resources]
    assert projects.count(arm.DYE) == 1 and "Player_Tex_Animation" in projects
    b = arm.Bfres(arm._unzstd((dest / arm.DYE_ANIM).read_bytes()))
    assert b.name(b.u64(32)) == arm.DYE + ".anim"
    assert b.u32(28) == len(b.raw)
    ptrs = set(arm.pointers(next(arm.relocation_groups(b))))
    tracks = {}
    for i in range(b.u16(0xe4)):
        clip = b.u64(0x68) + i * 112
        start = b.u64(clip + 40)
        name = b.name(b.u64(clip + 8))
        tracks[name] = []
        for j in range(b.u16(clip + 98)):
            p = start + j * 64
            assert set(range(p, p + 40, 8)) <= ptrs
            tracks[name].append(b.name(b.u64(p)))
            if name == "ZGW_Skin_ftp":
                assert b.u16(p + 42) == j and b.u16(p + 44) == 0
            if name == "ZGW_Skin_Red_fsp":
                assert b.u16(p + 40) == 3 * j
    assert tracks["ZGW_Nail_ftp"] == ["Mt_Upper_Nail"]
    assert tracks["ZGW_Skin_ftp"] == tracks["ZGW_Skin_Red_fsp"] == [
        "Mt_Upper_Skin_RaulSkin_" + part for part in "ABC"]


def check_nails(src, dest):
    import imgops
    import zgw_skin

    original = arm.txtg.Txtg.parse((src / arm.NAIL_NORMAL).read_bytes())
    smooth = arm.txtg.Txtg.parse((dest / arm.NAIL_NORMAL).read_bytes())
    assert smooth.kind == original.kind and smooth.mip_size(smooth.mips - 1) == (1, 1)
    xy = arm.txtg.decode(original)
    result = arm.txtg.decode(smooth)
    mask = zgw_skin.nail_islands(xy)
    interior = imgops.erode_box(mask, 11) > 0

    def detail(values):
        v = values.astype(np.float32)
        return np.mean((v - imgops.gaussian(v, 2))[interior] ** 2)

    assert detail(result) < detail(zgw_skin.soften_nails(xy))
    assert np.std(result[mask > 0]) > 1
    assert not list((dest / "TexToGo").glob("*NailUpper_Alb*"))


def main(zgw):
    src = zgw / "romfs"
    original = arm.Bfres(arm.mc_decompress((src / arm.HAND).read_bytes()))
    upper = arm.Bfres(arm.mc_decompress((src / arm.UPPER).read_bytes()))
    (ROOT / "build").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
        automatic = Path(tmp) / "automatic"
        arm.build(zgw, automatic)
        check_dyes(automatic / "romfs")
        check_nails(src, automatic / "romfs")
        print("automatic dye bindings passed", flush=True)
        for rings, tattoos, idle in itertools.product((False, True), repeat=3):
            out = Path(tmp) / f"{rings}-{tattoos}-{idle}"
            skin, nail = (4 if rings else 0), (11 if idle else 0)
            arm.build(zgw, out, rings=rings, tattoos=tattoos, idle=idle, skin=skin, nail=nail)
            dest = out / "romfs"
            assert not (dest / arm.HAND_PACK).exists() and not (dest / arm.DYE_ANIM).exists()
            check_model(original, upper, (dest / arm.HAND).read_bytes(), rings, skin, nail, tattoos)
            for mark in arm.MARKS:
                assert (dest / mark).exists() == (not tattoos)
                if not tattoos:
                    t = arm.txtg.Txtg.parse((dest / mark).read_bytes())
                    block = bytes.fromhex("fcfdffffffffffff0000000000000000") if t.kind[0] == "astc" else b"@" + bytes(15)
                    assert all(s.swizzled == block * (len(s.swizzled) // 16) for s in t.surfaces)
            assert (dest / arm.IDLE).exists() == idle
            marks = out / arm.RING_MARKS
            assert marks.exists() == rings
            if rings:
                listed = [l.split("#")[1].strip() for l in marks.read_text(encoding="utf-8").splitlines()[1:]]
                assert all(l.split()[1:3] == ["character", "0"] for l in marks.read_text(encoding="utf-8").splitlines()[1:])
                assert {f"Link_RaulSkin_Ring_{r}_Alb" for r in ("Fire", "Spirit", "Thunder", "Water", "Wind")} <= set(listed)
            if idle:
                check_idle((src / arm.IDLE).read_bytes(), (dest / arm.IDLE).read_bytes())
            print(f"rings={rings} tattoos={tattoos} idle={idle} passed", flush=True)


if __name__ == "__main__":
    main(Path(sys.argv[1]))
