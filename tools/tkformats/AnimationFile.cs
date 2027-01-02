using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;

namespace TotkFormats;

/// <summary>A piece of an animation file, with what its pointers lead to in place of their values.</summary>
internal sealed class AnimationBlock(byte[] data)
{
    public readonly byte[] Data = data;                                // the pointers' bytes are zero
    public readonly List<(int At, object Target)> Links = [];          // an AnimationBlock or a string
    /// <summary>
    /// An animation's size once the game has unpacked its curves, and where it is. Tools leave it out or count it in
    /// their own way, so it does not make two animations different.
    /// </summary>
    public (int At, uint Size) Baked;

    public bool Same(AnimationBlock other)
    {
        if (!Data.AsSpan().SequenceEqual(other.Data) || Links.Count != other.Links.Count) return false;
        for (int i = 0; i < Links.Count; i++) {
            var (at, a) = Links[i];
            var (otherAt, b) = other.Links[i];
            if (at != otherAt) return false;
            if (a is AnimationBlock x ? b is not AnimationBlock y || !x.Same(y) : !a.Equals(b)) return false;
        }
        return true;
    }
}

/// <summary>
/// An animation-only BFRES file of the game's version (10), such as Model/Player_Animation.anim.bfres: skeletal
/// animations (FSKA) and material animations (FMAA, the player's eyes). A file that holds anything else is refused.
/// </summary>
public sealed class AnimationFile
{
    private const int HeaderSize = 0xF0, SkeletalSize = 0x50, MaterialSize = 0x70;
    private const int NameAt = 0x20, SkeletalAt = 0x58, MaterialAt = 0x68, ExternalAt = 0xB8, StringsAt = 0xD0, CountsAt = 0xDC;
    // The header fields that lead to models and to other kinds of animation: none in these files
    private static readonly int[] OtherCounts = [0xDC, 0xDE, 0xE0, 0xE6, 0xE8, 0xEA];

    private byte[] _header = [];
    private string _name = "", _externalName = "";
    private readonly List<(string Name, AnimationBlock Head)> _skeletal = [], _material = [];

    public IReadOnlyList<string> Skeletal => [.. _skeletal.Select(a => a.Name)];
    public IReadOnlyList<string> Material => [.. _material.Select(a => a.Name)];

    internal List<(string Name, AnimationBlock Head)> List(bool material) => material ? _material : _skeletal;

    /// <summary>A file with this one's header and no animations.</summary>
    internal AnimationFile Empty() => new() { _header = _header, _name = _name, _externalName = _externalName };

    public bool Same(AnimationFile other) => Same(_skeletal, other._skeletal) && Same(_material, other._material);

    private static bool Same(List<(string Name, AnimationBlock Head)> a, List<(string Name, AnimationBlock Head)> b)
        => a.Count == b.Count && a.Zip(b).All(p => p.First.Name == p.Second.Name && p.First.Head.Same(p.Second.Head));

    /// <summary>For the check: what each animation holds as one text, and the number of pointers in the file.</summary>
    public Dictionary<string, string> Fingerprints(bool material)
    {
        var known = new Dictionary<AnimationBlock, string>(ReferenceEqualityComparer.Instance);
        return List(material).ToDictionary(a => a.Name, a => Of(a.Head), StringComparer.Ordinal);

        string Of(AnimationBlock block) => known.TryGetValue(block, out string? done) ? done : known[block] = Convert.ToHexString(SHA256.HashData(
            [.. block.Data, .. Encoding.UTF8.GetBytes(string.Concat(block.Links.Select(l => $"|{l.At}:{(l.Target is AnimationBlock b ? Of(b) : l.Target)}")))]));
    }

    public int Pointers { get; private set; }

    // ---- reading

    public static AnimationFile Read(byte[] data)
    {
        try {
            return new Reader(data).File();
        }
        catch (ArgumentException ex) {   // a range outside the file
            throw new InvalidDataException("The animation file is cut off or damaged.", ex);
        }
    }

    private sealed class Reader(byte[] d)
    {
        private readonly Dictionary<(int, int), AnimationBlock> _plain = [];
        private int _pointers;

        private ushort U16(int at) => BinaryPrimitives.ReadUInt16LittleEndian(d.AsSpan(at));
        private uint U32(int at) => BinaryPrimitives.ReadUInt32LittleEndian(d.AsSpan(at));
        private int Pointer(int at)
        {
            ulong v = BinaryPrimitives.ReadUInt64LittleEndian(d.AsSpan(at));
            return v < (ulong)d.Length ? (int)v : throw new InvalidDataException("The animation file has a pointer outside the file.");
        }
        private int At(int at) => checked((int)U32(at));
        private string Text(int at) => Encoding.UTF8.GetString(d.AsSpan(at + 2, U16(at)));

        public AnimationFile File()
        {
            if (d.Length < HeaderSize || !d.AsSpan(0, 8).SequenceEqual("FRES    "u8) || U32(8) != 0xA0000 || U16(0xC) != 0xFEFF) {
                throw new InvalidDataException("The animation file is not a BFRES file of the game's version.");
            }
            int external = Pointer(ExternalAt), names = Pointer(ExternalAt + 8);
            if (OtherCounts.Any(at => U16(at) != 0) || U16(0xEC) > 1 || U16(0xEC) == 1 && U32(external + 8) != 0) {
                throw new InvalidDataException("The animation file holds more than skeletal and material animations.");
            }
            var file = new AnimationFile { _header = d[..HeaderSize], _name = Text(Pointer(NameAt)) };
            if (U16(0xEC) == 1) file._externalName = Text(Pointer(names + 8 + 16 + 8));
            else file._header[0xEC] = 1;   // the game's files always have the one empty entry
            Animations(file._skeletal, SkeletalAt, U16(0xE2), SkeletalSize, "FSKA"u8, Skeletal);
            Animations(file._material, MaterialAt, U16(0xE4), MaterialSize, "FMAA"u8, Material);
            foreach (int at in new[] { NameAt, SkeletalAt, SkeletalAt + 8, MaterialAt, MaterialAt + 8, ExternalAt, ExternalAt + 8, StringsAt }) {
                if (Pointer(at) != 0) _pointers++;
            }
            foreach (int at in new[] { SkeletalAt + 8, MaterialAt + 8, ExternalAt + 8 }) if (Pointer(at) != 0) _pointers += At(Pointer(at) + 4) + 1;
            file.Pointers = _pointers;
            return file;
        }

        private void Animations(List<(string, AnimationBlock)> list, int field, int count, int size, ReadOnlySpan<byte> magic, Func<int, AnimationBlock> read)
        {
            int table = Pointer(field);
            for (int i = 0; i < count; i++) {
                int at = table + i * size;
                if (!d.AsSpan(at, 4).SequenceEqual(magic)) throw new InvalidDataException("The animation file's list is damaged.");
                list.Add((Text(Pointer(at + 8)), read(at)));
            }
        }

        private AnimationBlock Block(int at, int size) => new(d.AsSpan(at, size).ToArray());

        // A block without pointers; one that several animations share is read once.
        private AnimationBlock Plain(int at, int size)
            => _plain.TryGetValue((at, size), out var known) ? known : _plain[(at, size)] = Block(at, size);

        private void Link(AnimationBlock block, int start, int at, Func<int, object>? read)
        {
            int target = Pointer(start + at);
            block.Data.AsSpan(at, 8).Clear();
            if (target == 0) return;
            _pointers++;
            if (read is null) throw new InvalidDataException("The animation file has data of an unknown kind.");
            block.Links.Add((at, read(target)));
        }

        private void Baked(AnimationBlock head, int start, int at)
        {
            head.Baked = (at, U32(start + at));
            head.Data.AsSpan(at, 4).Clear();
        }

        private AnimationBlock Skeletal(int at)
        {
            var head = Block(at, SkeletalSize);
            int bones = U16(at + 0x4C);
            Baked(head, at, 0x48);
            Link(head, at, 0x08, Text);
            Link(head, at, 0x10, Text);
            Link(head, at, 0x18, null);          // the skeleton it is bound to, set by the game
            Link(head, at, 0x20, p => Plain(p, 2 * bones));
            Link(head, at, 0x28, p => Bones(p, bones));
            int notes = U16(at + 0x4E);          // such as the frames at which a foot is on the ground
            Link(head, at, 0x30, notes == 0 ? null : p => Notes(p, notes));
            Link(head, at, 0x38, notes == 0 ? null : NoteNames);
            return head;
        }

        private AnimationBlock Notes(int start, int count)
        {
            var notes = Block(start, 0x40 * count);
            for (int i = 0; i < count; i++) {
                int at = 0x40 * i, values = At(start + at + 0x10);
                int type = d[start + at + 0x14];   // numbers, texts or bytes
                int size = type switch { 0 or 1 => 4, 2 => 8, 4 => 1, _ => throw new InvalidDataException("An animation has a note of an unknown kind.") };
                Link(notes, start, at, Text);
                Link(notes, start, at + 8, values == 0 ? null : p => type == 2 ? Texts(p, values) : Plain(p, size * values));
            }
            return notes;
        }

        private AnimationBlock Texts(int start, int count)
        {
            var texts = Block(start, checked(8 * count));
            for (int i = 0; i < count; i++) Link(texts, start, 8 * i, Text);
            return texts;
        }

        private AnimationBlock NoteNames(int start)
        {
            int entries = At(start + 4) + 1;
            var names = Block(start, checked(8 + 16 * entries));
            for (int i = 0; i < entries; i++) Link(names, start, 16 + 16 * i, Text);
            return names;
        }

        private AnimationBlock Bones(int start, int count)
        {
            var bones = Block(start, 0x38 * count);
            for (int i = 0; i < count; i++) {
                int at = 0x38 * i, bone = start + at, curves = d[bone + 0x2E];
                uint flags = U32(bone + 0x28);
                int rest = 12 * (int)(flags >> 3 & 1) + 16 * (int)(flags >> 4 & 1) + 12 * (int)(flags >> 5 & 1);   // scale, rotation, place
                Link(bones, start, at, Text);
                Link(bones, start, at + 8, curves == 0 ? null : p => Curves(p, curves));
                if (rest != 0) Link(bones, start, at + 0x10, p => Plain(p, rest));
                else bones.Data.AsSpan(at + 0x10, 8).Clear();   // some tools leave a pointer to no values here
                Link(bones, start, at + 0x18, null);
                Link(bones, start, at + 0x20, null);
            }
            return bones;
        }

        private AnimationBlock Curves(int start, int count)
        {
            var curves = Block(start, 0x30 * count);
            for (int i = 0; i < count; i++) {
                int at = 0x30 * i, curve = start + at, kind = U16(curve + 0x10), keys = U16(curve + 0x12);
                int Width(int bits) => bits switch { 0 => 4, 1 => 2, 2 => 1, _ => throw new InvalidDataException("An animation curve has an unknown number type.") };
                int type = kind >> 4 & 7, perKey = type switch { 0 => 4, 1 => 2, 2 or 4 or 6 => 1, _ => throw new InvalidDataException("An animation curve is of an unknown kind.") };
                Link(curves, start, at, p => Plain(p, Width(kind & 3) * keys));
                Link(curves, start, at + 8, p => Plain(p, Width(kind >> 2 & 3) * perKey * keys));
            }
            return curves;
        }

        private AnimationBlock Material(int at)
        {
            var head = Block(at, MaterialSize);
            int materials = U16(at + 0x62);
            Baked(head, at, 0x5C);
            if (U16(at + 0x60) != 0) throw new InvalidDataException("A material animation has user data.");
            Link(head, at, 0x08, Text);
            Link(head, at, 0x10, Text);
            Link(head, at, 0x18, null);
            Link(head, at, 0x20, p => Plain(p, 2 * materials));
            Link(head, at, 0x28, p => Materials(p, materials));
            for (int k = 0x30; k < 0x58; k += 8) Link(head, at, k, null);   // textures and user data
            return head;
        }

        private AnimationBlock Materials(int start, int count)
        {
            var list = Block(start, 0x40 * count);
            for (int i = 0; i < count; i++) {
                int at = 0x40 * i, one = start + at;
                int parameters = U16(one + 0x32), patterns = U16(one + 0x34), constants = U16(one + 0x36), curves = U16(one + 0x38);
                if (patterns != 0) throw new InvalidDataException("A material animation changes textures.");
                Link(list, start, at, Text);
                Link(list, start, at + 8, parameters == 0 ? null : p => Parameters(p, parameters));
                Link(list, start, at + 0x10, null);
                Link(list, start, at + 0x18, curves == 0 ? null : p => Curves(p, curves));
                Link(list, start, at + 0x20, constants == 0 ? null : p => Plain(p, 8 * constants));
            }
            return list;
        }

        private AnimationBlock Parameters(int start, int count)
        {
            var list = Block(start, 0x18 * count);
            for (int i = 0; i < count; i++) {
                // The name. The game's files have eight bytes there that lead nowhere, other tools an empty text: no difference
                int at = 0x18 * i;
                if (BinaryPrimitives.ReadUInt64LittleEndian(d.AsSpan(start + at)) < (ulong)d.Length) Link(list, start, at, Text);
                else {
                    list.Data.AsSpan(at, 8).Clear();
                    list.Links.Add((at, ""));
                }
            }
            return list;
        }
    }

    // ---- writing

    public byte[] Write()
    {
        using var w = new ByteWriter(bigEndian: false, 64 << 20);
        var links = new List<(int At, object Target)>();   // where a pointer goes and what it leads to
        var placed = new Dictionary<AnimationBlock, int>(ReferenceEqualityComparer.Instance);
        var texts = new SortedDictionary<string, int>(StringComparer.Ordinal) { [""] = 0, [_name] = 0, [_externalName] = 0 };
        var pending = new Stack<AnimationBlock>();

        void Put(AnimationBlock block)
        {
            placed[block] = w.Position;
            w.Append(block.Data);
            if (block.Baked.At > 0) w.Set32(placed[block] + block.Baked.At, block.Baked.Size);
            foreach (var (at, target) in block.Links) {
                links.Add((placed[block] + at, target));
                if (target is string text) texts[text] = 0;
            }
        }

        w.Append(_header);
        foreach (var list in new[] { _skeletal, _material }) foreach (var (_, head) in list) Put(head);
        w.Align(16);
        int external = w.Reserve(16);
        int skeletalNames = Names(w, links, [.. _skeletal.Select(a => a.Name)]);
        int materialNames = _material.Count == 0 ? 0 : Names(w, links, [.. _material.Select(a => a.Name)]);
        int externalNames = Names(w, links, [_externalName]);
        foreach (var (_, head) in _skeletal.Concat(_material)) {
            pending.Push(head);
            while (pending.TryPop(out var block)) {
                foreach (var (_, target) in block.Links) {
                    if (target is not AnimationBlock next || placed.ContainsKey(next)) continue;
                    w.Align(8);
                    Put(next);
                    pending.Push(next);
                }
            }
        }

        w.Align(8);
        int pool = w.Reserve(0x14);
        "_STR"u8.CopyTo(Span(w, pool, 4));
        w.Set32(pool + 0x10, (uint)texts.Count - 1);   // the empty text in front is not counted
        foreach (string text in texts.Keys.ToArray()) {
            byte[] bytes = Encoding.UTF8.GetBytes(text);
            w.Align(2);
            texts[text] = w.Reserve(2 + bytes.Length + 1);
            w.Set16(texts[text], checked((ushort)bytes.Length));
            bytes.CopyTo(Span(w, texts[text] + 2, bytes.Length));
        }
        w.Align(4);
        int poolEnd = w.Position;

        void Header(int at, int target)
        {
            w.Set64(at, (ulong)target);
            if (target != 0) links.Add((at, target));
        }
        Header(NameAt, texts[_name]);
        Header(SkeletalAt, _skeletal.Count == 0 ? 0 : HeaderSize);
        Header(SkeletalAt + 8, skeletalNames);
        Header(MaterialAt, _material.Count == 0 ? 0 : HeaderSize + SkeletalSize * _skeletal.Count);
        Header(MaterialAt + 8, materialNames);
        Header(ExternalAt, external);
        Header(ExternalAt + 8, externalNames);
        Header(StringsAt, texts[""]);
        w.Set32(StringsAt + 8, (uint)(poolEnd - pool));
        w.Set16(0xE2, checked((ushort)_skeletal.Count));
        w.Set16(0xE4, checked((ushort)_material.Count));
        foreach (var (at, target) in links) {
            w.Set64(at, (ulong)(target switch { string text => texts[text], AnimationBlock block => placed[block], int place => place, _ => 0 }));
        }

        w.Align(8);
        int relocations = w.Position;
        w.Set32(pool + 8, (uint)(relocations - pool));
        Relocations(w, poolEnd, [.. links.Select(l => l.At).Order()]);
        w.Set32(0x10, (uint)texts[_name] + 2);
        w.Set16(0x16, (ushort)pool);
        w.Set32(0x18, (uint)relocations);
        w.Set32(0x1C, (uint)w.Position);
        return w.Written.ToArray();
    }

    private static Span<byte> Span(ByteWriter w, int at, int size)
        => System.Runtime.InteropServices.MemoryMarshal.CreateSpan(ref System.Runtime.InteropServices.MemoryMarshal.GetReference(w.Written[at..]), size);

    /// <summary>
    /// The table the game finds an animation by its name with: a tree over the names' bits, each name read as one big
    /// number. Every entry names the bit it asks about and the entries to go on with.
    /// </summary>
    private static int Names(ByteWriter w, List<(int At, object Target)> links, string[] names)
    {
        var keys = new byte[names.Length + 1][];
        keys[0] = [];
        var bit = new int[keys.Length];
        var parent = new int[keys.Length];
        var next = new int[keys.Length, 2];
        bit[0] = -1;
        static int Bit(byte[] key, int n) => n >= 0 && n >> 3 < key.Length ? key[^((n >> 3) + 1)] >> (n & 7) & 1 : 0;
        static int Lowest(byte[] a, byte[] b)
        {
            for (int n = 0; n < 8 * Math.Max(a.Length, b.Length); n++) if (Bit(a, n) != Bit(b, n)) return n;
            throw new InvalidDataException("Two animations of a file have the same name.");
        }

        for (int i = 1; i < keys.Length; i++) {
            byte[] key = keys[i] = Encoding.UTF8.GetBytes(names[i - 1]);
            if (key.Length == 0) {   // the one entry of an unnamed file
                next[0, 0] = i;
                next[i, 1] = i;
                continue;
            }
            int at = next[0, 0], from = 0;
            while (bit[at] > bit[from]) (from, at) = (at, next[at, Bit(key, bit[at])]);
            int ask = Lowest(keys[at], key);
            (from, at) = (0, next[0, 0]);
            while (bit[at] > bit[from] && bit[at] < ask) (from, at) = (at, next[at, Bit(key, bit[at])]);
            bit[i] = ask;
            int side = Bit(key, ask);
            next[i, side] = i;
            next[i, side ^ 1] = at;
            next[from, from == 0 ? 0 : Bit(key, bit[from])] = i;
        }

        w.Align(8);
        int start = w.Reserve(8 + 16 * keys.Length);
        w.Set32(start + 4, (uint)names.Length);
        for (int i = 0; i < keys.Length; i++) {
            int at = start + 8 + 16 * i;
            w.Set32(at, (uint)bit[i]);
            w.Set16(at + 4, (ushort)next[i, 0]);
            w.Set16(at + 6, (ushort)next[i, 1]);
            links.Add((at + 8, i == 0 ? "" : names[i - 1]));
        }
        return start;
    }

    /// <summary>The list of every pointer in the file, which the game turns into addresses when it loads the file.</summary>
    private static void Relocations(ByteWriter w, int end, int[] pointers)
    {
        // Pointers side by side, then such groups at the same distance from each other
        var groups = new List<(int At, int Count)>();
        foreach (int at in pointers) {
            if (groups.Count > 0 && groups[^1] is var (last, n) && at == last + 8 * n && n < 255) groups[^1] = (last, n + 1);
            else groups.Add((at, 1));
        }
        var entries = new List<(int At, int Repeats, int Count, int Gap)>();
        for (int i = 0; i < groups.Count;) {
            var (at, count) = groups[i];
            int repeats = 1, step = i + 1 < groups.Count ? groups[i + 1].At - at : 0, gap = step / 8 - count;
            if (step % 8 == 0 && gap is >= 0 and <= 255) {
                while (i + repeats < groups.Count && repeats < ushort.MaxValue && groups[i + repeats] == (at + repeats * step, count)) repeats++;
            }
            entries.Add((at, repeats, count, repeats > 1 ? gap : 0));
            i += repeats;
        }

        const int Sections = 5;   // as the game's files have it: all in the first, four empty
        int start = w.Reserve(0x10 + 0x18 * Sections + 8 * entries.Count);
        "_RLT"u8.CopyTo(Span(w, start, 4));
        w.Set32(start + 4, (uint)start);
        w.Set32(start + 8, Sections);
        for (int i = 0; i < Sections; i++) {
            int at = start + 0x10 + 0x18 * i;
            w.Set32(at + 8, i == 0 ? 0 : (uint)end);
            w.Set32(at + 12, i == 0 ? (uint)end : 0);
            w.Set32(at + 16, i == 0 ? 0 : (uint)entries.Count);
            w.Set32(at + 20, i == 0 ? (uint)entries.Count : 0);
        }
        for (int i = 0; i < entries.Count; i++) {
            int at = start + 0x10 + 0x18 * Sections + 8 * i;
            w.Set32(at, (uint)entries[i].At);
            w.Set16(at + 4, (ushort)entries[i].Repeats);
            w.Set8(at + 6, (byte)entries[i].Count);
            w.Set8(at + 7, (byte)entries[i].Gap);
        }
    }
}
