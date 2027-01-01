using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;

namespace TotkFormats;

/// <summary>
/// An animation graph of the game's version (ASB 0x417), such as AS/Player.root.asb. Its commands ("Wait", "Jump") each
/// start at a node; the nodes choose, blend and play animations by the graph's parameters. This class reads a graph and
/// can add to it; everything it was not asked to change stays as it is in the file.
/// </summary>
public sealed class AnimationGraph
{
    private const int HeaderSize = 0x6C, CommandSize = 0x30, NodeSize = 0x24, SyncSize = 0x18, CalcSize = 0x20;

    // Where the header keeps each count and offset
    private const int CommandCount = 0x0C, NodeCount = 0x10, EventCount = 0x14, LayerCount = 0x18, SyncCount = 0x1C, Parameters = 0x20,
        Strings = 0x24, Enums = 0x28, StateTransitions = 0x2C, EventOffsets = 0x30, Layers = 0x34, Syncs = 0x38, SyncIndices = 0x3C,
        Calcs = 0x40, CalcCount = 0x44, BoneGroups = 0x48, BoneGroupCount = 0x4C, StringSize = 0x50, Transitions = 0x54, Expressions = 0x60,
        CommandGroups = 0x64;
    private static readonly int[] HeaderOffsets = [0x20, 0x24, 0x28, 0x2C, 0x30, 0x34, 0x38, 0x3C, 0x40, 0x48, 0x54, 0x58, 0x5C, 0x60, 0x64, 0x68];

    /// <summary>The kinds of parameter, in the order of the parameter table, and the size of a value of each.</summary>
    private enum Kind { String, Int, Float, Bool, Vector, Pointer }
    private static readonly int[] ValueSizes = [4, 4, 4, 4, 12, 4];

    /// <summary>A node's links to others come in six groups; a child's entry holds a condition before the node's number.</summary>
    private enum Group { State, Unknown, Child, Transition, Event, Frame }

    private enum Node : ushort
    {
        FloatSelector = 1, StringSelector = 2, Skeletal = 3, State = 4, Blender = 6, Sequential = 7, IntSelector = 8, Simultaneous = 9,
        Event = 10, Material = 11, FrameController = 12, Dummy = 13, RandomSelector = 14, TagSelector = 16, BoneSelector = 17, Bone = 18,
        InitialFrame = 19, BoneBlender = 20, BoolSelector = 21, Alert = 22, Subtract = 23, Shape = 24, Unknown7 = 25,
    }

    /// <summary>
    /// What the front of a node's body holds: its size, which of its values may name a parameter instead (a flag word, then
    /// the value) and which are text. Null: a type the code leaves alone.
    /// </summary>
    private sealed record Shape(int Size, (int At, Kind Kind)[] Values, int[] Texts, bool Known = true);

    private static Shape ShapeOf(Node type) => type switch {
        Node.FloatSelector => new(0x14, [(0, Kind.Float)], []),
        Node.StringSelector => new(0x14, [], [], false),
        Node.Skeletal => new(0x20, [(0, Kind.String), (0x18, Kind.Float)], []),
        Node.State => new(0, [], [], false),
        Node.Blender => new(0x0C, [(0, Kind.Float)], []),
        Node.Sequential => new(0x18, [(0, Kind.Bool)], []),
        Node.IntSelector => new(0x14, [(0, Kind.Int)], []),
        Node.Simultaneous => new(4, [], []),
        Node.Event => new(4, [], []),
        Node.Material => new(0x14, [], [8]),
        Node.FrameController => new(0x78, [(0, Kind.Float), (8, Kind.Float), (0x10, Kind.Float), (0x1C, Kind.Bool), (0x24, Kind.Bool), (0x2C, Kind.Int),
            (0x34, Kind.Int), (0x3C, Kind.Bool), (0x44, Kind.Float), (0x4C, Kind.Float), (0x54, Kind.Float), (0x60, Kind.Float)], []),
        Node.Dummy => new(0x10, [], []),
        Node.RandomSelector => new(0x18, [], []),
        Node.TagSelector => new(4, [], [], false),
        Node.BoneSelector => new(0x20, [], [4, 0x0C]),
        Node.Bone => new(0x20, [], [], false),
        Node.InitialFrame => new(0x34, [], [0x14, 0x1C], false),
        Node.BoneBlender => new(0x1C, [(0, Kind.String), (0x0C, Kind.Float)], []),
        Node.BoolSelector => new(0x14, [(0, Kind.Bool)], []),
        Node.Alert => new(8, [], [], false),
        Node.Subtract => new(0, [], []),
        Node.Shape => new(8, [], [], false),
        Node.Unknown7 => new(0, [], [], false),
        _ => throw new InvalidDataException($"The animation graph has a node of an unknown type ({(int)type})."),
    };

    private static int EntrySize(Node type, Group group) => group switch {
        Group.Child => type switch {
            Node.FloatSelector or Node.Blender or Node.BoneSelector => 20,
            Node.RandomSelector or Node.IntSelector or Node.StringSelector => 12,
            Node.TagSelector => 8,
            _ => 4,
        },
        Group.Transition => 8,
        _ => 4,
    };

    private readonly byte[] _d;
    private readonly int _nodes;
    private readonly Dictionary<string, int> _commands = new(StringComparer.Ordinal);   // name -> its number
    private readonly List<(string Name, uint Flags, byte[] Value)>[] _parameters = new List<(string, uint, byte[])>[6];
    private byte[]?[]? _prints;

    private ushort U16(int at) => BinaryPrimitives.ReadUInt16LittleEndian(_d.AsSpan(at));
    private uint U32(int at) => BinaryPrimitives.ReadUInt32LittleEndian(_d.AsSpan(at));
    private int At(int at) => U32(at) is var v && v <= _d.Length ? (int)v : throw new InvalidDataException("The animation graph has an offset outside the file.");

    private string Text(uint offset)
    {
        var rest = _d.AsSpan(At(Strings))[checked((int)offset)..];
        return Encoding.UTF8.GetString(rest[..rest.IndexOf((byte)0)]);
    }

    public IReadOnlyCollection<string> Commands => _commands.Keys;
    public int Nodes => At(NodeCount);
    public int ParameterCount => _parameters.Sum(p => p.Count);

    private AnimationGraph(byte[] data)
    {
        _d = data;
        if (data.Length < HeaderSize || !data.AsSpan(0, 4).SequenceEqual("ASB "u8) || U32(4) != 0x417) {
            throw new InvalidDataException("The animation graph is not of the game's version.");
        }
        if (U32(Expressions) != 0) throw new InvalidDataException("The animation graph holds expressions.");
        _nodes = HeaderSize + CommandSize * At(CommandCount);
        // The sections additions go to the ends of, in the order the game's files have them
        int[] order = [_nodes + NodeSize * At(NodeCount), At(EventOffsets) + 4 * At(EventCount), At(SyncIndices), At(Syncs), At(Syncs) + SyncSize * At(SyncCount),
            At(StateTransitions), At(Transitions), At(Parameters), At(Layers), At(Strings), _d.Length];
        if (order[0] != At(EventOffsets) || !order.SequenceEqual(order.Order()) || At(Strings) + At(StringSize) != _d.Length) {
            throw new InvalidDataException("The animation graph's sections are not in the usual order.");
        }
        for (int i = 0; i < At(CommandCount); i++) _commands.Add(Text(U32(HeaderSize + CommandSize * i)), i);
        ReadParameters();
    }

    public static AnimationGraph Read(byte[] data)
    {
        try {
            var graph = new AnimationGraph(data);
            _ = graph.Offsets().Count;   // walks every table
            return graph;
        }
        catch (Exception ex) when (ex is ArgumentException or IndexOutOfRangeException or OverflowException) {
            throw new InvalidDataException("The animation graph is cut off or damaged.", ex);
        }
    }

    private void ReadParameters()
    {
        int table = At(Parameters), total = Enumerable.Range(0, 6).Sum(k => U16(table + 8 * k)), entries = table + 48, values = entries + 4 * total;
        for (int k = 0; k < 6; k++) {
            _parameters[k] = [];
            int first = U16(table + 8 * k + 2), value = values + At(table + 8 * k + 4);
            for (int i = 0; i < U16(table + 8 * k); i++) {
                uint entry = U32(entries + 4 * (first + i));
                _parameters[k].Add((Text(entry & 0x3FFFFF), entry & ~0x3FFFFFu, _d.AsSpan(value + ValueSizes[k] * i, ValueSizes[k]).ToArray()));
            }
        }
    }

    // ---- nodes

    private int NodeAt(int node) => (uint)node < (uint)At(NodeCount) ? _nodes + NodeSize * node : throw new InvalidDataException("The animation graph links to a node that is not there.");
    private Node TypeOf(int node) => (Node)U16(NodeAt(node));
    private int BodyOf(int node) => At(NodeAt(node) + 8);
    private int RootOf(string command) => U16(HeaderSize + CommandSize * _commands[command] + 0x2C);

    /// <summary>The links of a node: the group, where the entry is and how long it is. The linked node's number ends it.</summary>
    private List<(Group Group, int Entry, int Size)> Links(int node)
    {
        var type = TypeOf(node);
        int counts = BodyOf(node) + ShapeOf(type).Size, pointer = counts + 12;
        var links = new List<(Group, int, int)>();
        for (int g = 0; g < 6; g++) {
            for (int i = 0; i < _d[counts + 2 * g]; i++, pointer += 4) links.Add(((Group)g, At(pointer), EntrySize(type, (Group)g)));
        }
        return links;
    }

    /// <summary>The body is the front part, the link counts, a pointer for each link and the links' entries.</summary>
    private int BodySize(int node)
    {
        var links = Links(node);
        int start = BodyOf(node), entries = start + ShapeOf(TypeOf(node)).Size + 12 + 4 * links.Count;
        return links.Select(l => l.Entry + l.Size).Append(entries).Max() - start;
    }

    /// <summary>True for the last choice of a selector, the one for every other value: text stands where the lower bound is.</summary>
    private bool IsDefault(Node type, List<(Group Group, int Entry, int Size)> links, int i)
    {
        int at = links[i].Entry;
        return type is Node.FloatSelector or Node.BoneSelector && links[i].Group == Group.Child && (i + 1 == links.Count || links[i + 1].Group != Group.Child)
            && U32(at) == 0 && U32(at + 8) == 0 && U32(at + 12) == 0 && U32(at + 4) is > 0 and var text && text < U32(StringSize)
            && _d[At(Strings) + (int)text - 1] == 0 && Text(text) is "" or "\u305d\u306e\u4ed6";
    }

    private static (int At, Kind Kind)[] ConditionsOf(Node type, Group group) => group != Group.Child ? [] : type switch {
        Node.FloatSelector or Node.Blender or Node.BoneSelector => [(0, Kind.Float), (8, Kind.Float)],
        Node.IntSelector => [(0, Kind.Int)],
        _ => [],
    };

    /// <summary>The pointers inside an event: where each is, and if only its low three bytes are the offset.</summary>
    private List<(int At, bool Short)> EventPointers(int start)
    {
        var found = new List<(int, bool)>();
        var tables = new HashSet<int>();
        foreach (int record in EventRecords(start)) {
            found.Add((record + 8, false));
            int table = At(record + 8);
            if (tables.Add(table)) for (int i = 0; i < At(table); i++) found.Add((table + 4 + 4 * i, true));
        }
        return found;
    }

    /// <summary>Triggers first, then held ones, which also have an end.</summary>
    private IEnumerable<int> EventRecords(int start)
    {
        int triggers = At(start), holds = At(start + 4);
        for (int i = 0; i < triggers; i++) yield return start + 8 + 0x18 * i;
        for (int i = 0; i < holds; i++) yield return start + 8 + 0x18 * triggers + 0x1C * i;
    }

    private static Kind EventKind(uint entry) => (entry >> 24) switch {
        0x10 => Kind.Bool, 0x20 => Kind.Int, 0x30 => Kind.Float, 0x40 => Kind.String, 0x50 => Kind.Vector,
        _ => throw new InvalidDataException("An event of the animation graph has a value of an unknown kind."),
    };

    // ---- comparing

    /// <summary>The value at a flag word: itself, or the name of the parameter or the settings of the controller it takes it from.</summary>
    private string Value(int at, Kind kind)
    {
        uint flags = U32(at);
        if (flags >> 31 == 0) return kind == Kind.String ? Text(U32(at + 4)) : U32(at + 4).ToString("x");
        if ((flags >> 30 & 1) == 0) return $"<{flags >> 16:x} {_parameters[(int)kind][(int)(flags & 0xFFFF)].Name}>";
        return $"<{flags >> 16:x} {Convert.ToHexString(_d, At(Calcs) + CalcSize * (int)(flags & 0xFFFF), CalcSize)}>";
    }

    private string Tags(int list)
        => list == 0 ? "" : string.Join(',', Enumerable.Range(0, At(list)).Select(i => Text(U32(list + 4 + 4 * i))));

    private string EventText(int start)
    {
        var text = new StringBuilder();
        int triggers = At(start), n = 0;
        foreach (int record in EventRecords(start)) {
            bool held = n++ >= triggers;
            text.Append(held).Append(Text(U32(record))).Append(U32(record + 4)).Append(Convert.ToHexString(_d, record + 12, held ? 0x10 : 0x0C));
            int table = At(record + 8);
            for (int i = 0; i < At(table); i++) {
                uint entry = U32(table + 4 + 4 * i);
                int value = (int)(entry & 0xFFFFFF);
                var kind = EventKind(entry);
                text.Append(';').Append(entry >> 24).Append(Value(value, kind));
                if (kind == Kind.Vector && U32(value) >> 31 == 0) text.Append(Convert.ToHexString(_d, value + 8, 8));
            }
            text.Append('\n');
        }
        return text.ToString();
    }

    /// <summary>
    /// What a node does by itself, with names in place of offsets and numbers: equal for the same node of two files.
    /// The ids of its sync controls are left out, which tools write anew.
    /// </summary>
    private string Describe(int node)
    {
        var type = TypeOf(node);
        var shape = ShapeOf(type);
        int head = NodeAt(node), body = BodyOf(node);
        var front = _d.AsSpan(body, shape.Size).ToArray();
        var text = new StringBuilder($"{type} {_d[head + 2]} {_d[head + 3]} {U16(head + 0x12)} {Tags(At(head + 4))}|");
        foreach (var (at, kind) in shape.Values) {
            text.Append(Value(body + at, kind)).Append(' ');
            front.AsSpan(at, 8).Clear();
        }
        foreach (int at in shape.Texts) {
            text.Append(Text(U32(body + at))).Append(' ');
            front.AsSpan(at, 4).Clear();
        }
        if (type == Node.InitialFrame) {
            text.Append(Tags(At(body + 4)));
            front.AsSpan(4, 4).Clear();
        }
        if (type == Node.Event) {
            text.Append(EventText(At(At(EventOffsets) + 4 * At(body))));
            front.AsSpan(0, 4).Clear();
        }
        text.Append(Convert.ToHexString(front));
        for (int i = 0; i < U16(head + 0x0E); i++) text.Append('c').Append(Convert.ToHexString(_d, At(Calcs) + CalcSize * (U16(head + 0x0C) + i), CalcSize));
        foreach (int sync in SyncsOf(node)) {
            int at = At(Syncs) + SyncSize * sync, values = At(at + 4);
            text.Append('s').Append(U32(at)).Append(' ').Append(Value(values, Kind.Float)).Append(Convert.ToHexString(_d, values + 8, SyncValues(sync) - 8));
        }
        var links = Links(node);
        for (int i = 0; i < links.Count; i++) {
            var (group, entry, size) = links[i];
            text.Append('\n').Append(group);
            if (IsDefault(type, links, i)) text.Append("default");
            else if (type == Node.TagSelector && group == Group.Child) text.Append(U32(entry) == uint.MaxValue ? "default" : Tags(At(entry)));
            else if (group == Group.Transition) text.Append(TransitionText(At(entry)));
            else {
                var conditions = ConditionsOf(type, group);
                foreach (var (at, kind) in conditions) text.Append(Value(entry + at, kind)).Append(' ');
                if (conditions.Length * 8 < size - 4) text.Append(Convert.ToHexString(_d, entry + conditions.Length * 8, size - 4 - conditions.Length * 8));
            }
        }
        return text.ToString();
    }

    private string TransitionText(int group)
    {
        int at = At(Transitions) + 8 + 12 * group, count = At(at), list = At(at + 8);
        return string.Join(';', Enumerable.Range(0, count).Select(i => list + 0x20 * i)
            .Select(t => $"{Text(U32(t))},{Text(U32(t + 4))},{U32(t + 8)},{Text(U32(t + 12))},{Convert.ToHexString(_d, t + 16, 16)}"));
    }

    private IEnumerable<int> SyncsOf(int node)
    {
        int head = NodeAt(node);
        for (int i = 0; i < _d[head + 2]; i++) yield return At(At(SyncIndices) + 4 * (U16(head + 0x10) + i));
    }

    private int SyncValues(int sync) => U32(At(Syncs) + SyncSize * sync) switch {
        0 => 12, 1 => 24, _ => throw new InvalidDataException("The animation graph has a sync control of an unknown kind."),
    };

    /// <summary>A hash of everything a node leads to, equal for equal parts of two graphs.</summary>
    private byte[] Print(int node)
    {
        _prints ??= new byte[Nodes][];
        if (_prints[node] is { } known) return known;
        _prints[node] = [];   // a loop back to this node
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        hash.AppendData(Encoding.UTF8.GetBytes(Describe(node)));
        foreach (var (group, entry, size) in Links(node)) if (group != Group.Transition) hash.AppendData(Print(At(entry + size - 4)));
        return _prints[node] = hash.GetHashAndReset();
    }

    /// <summary>A command of this graph does the same as the command of the other one.</summary>
    public bool SameCommand(string command, AnimationGraph other)
        => _commands.TryGetValue(command, out int mine) && other._commands.TryGetValue(command, out int theirs)
           && _d.AsSpan(HeaderSize + CommandSize * mine + 8, 0x24).SequenceEqual(other._d.AsSpan(HeaderSize + CommandSize * theirs + 8, 0x24))
           && Tags(At(HeaderSize + CommandSize * mine + 4)) == other.Tags(other.At(HeaderSize + CommandSize * theirs + 4))
           && Print(RootOf(command)).AsSpan().SequenceEqual(other.Print(other.RootOf(command)));

    /// <summary>A command still leads to all the game's own one does: a mod put a choice in front of it.</summary>
    public bool Wraps(string command, AnimationGraph game)
    {
        if (!_commands.ContainsKey(command) || !game._commands.ContainsKey(command)) return false;
        byte[] own = game.Print(game.RootOf(command));
        var seen = new HashSet<int>();
        var next = new Stack<int>([RootOf(command)]);
        while (next.TryPop(out int node)) {
            if (!seen.Add(node)) continue;
            if (Print(node).AsSpan().SequenceEqual(own)) return true;
            foreach (var (_, entry, size) in Links(node)) next.Push(At(entry + size - 4));
        }
        return false;
    }

    /// <summary>
    /// The graph has other layers, bone groups, controllers or transitions than the game's. Commands cannot carry these
    /// into another mod's file, so a merge keeps the file that has them.
    /// </summary>
    public bool HasOwnTables(AnimationGraph game)
        => new[] { LayerCount, CalcCount, BoneGroupCount }.Any(at => At(at) != game.At(at)) || At(At(Transitions)) != game.At(game.At(Transitions));

    // ---- adding

    /// <summary>Every place in the file that holds an offset into it, and if only its low three bytes are the offset.</summary>
    private List<(int At, bool Short)> Offsets()
    {
        var found = new List<(int, bool)>();
        void Add(int at, bool mayBeNone = false)
        {
            if (!mayBeNone || U32(at) is not (0 or uint.MaxValue)) found.Add((at, false));
        }
        foreach (int at in HeaderOffsets) Add(at, mayBeNone: true);
        for (int i = 0; i < At(CommandCount); i++) Add(HeaderSize + CommandSize * i + 4, mayBeNone: true);
        for (int i = 0; i < Nodes; i++) {
            var type = TypeOf(i);
            Add(NodeAt(i) + 4, mayBeNone: true);
            Add(NodeAt(i) + 8);
            int pointer = BodyOf(i) + ShapeOf(type).Size + 12;
            var entries = new HashSet<int>();
            foreach (var (group, entry, _) in Links(i)) {
                Add(pointer);
                pointer += 4;
                if (type == Node.TagSelector && group == Group.Child && entries.Add(entry)) Add(entry, mayBeNone: true);
            }
            if (type == Node.InitialFrame) Add(BodyOf(i) + 4, mayBeNone: true);
        }
        for (int i = 0; i < At(SyncCount); i++) Add(At(Syncs) + SyncSize * i + 4);
        var events = new HashSet<int>();
        for (int i = 0; i < At(EventCount); i++) {
            Add(At(EventOffsets) + 4 * i);
            if (events.Add(At(At(EventOffsets) + 4 * i))) found.AddRange(EventPointers(At(At(EventOffsets) + 4 * i)));
        }
        for (int i = 0; i < At(At(Transitions)); i++) Add(At(Transitions) + 8 + 12 * i + 8);
        if (At(CommandGroups) is > 0 and var groups) for (int i = 0; i < At(groups); i++) Add(groups + 4 + 4 * i);
        for (int i = 0; i < At(BoneGroupCount); i++) Add(At(BoneGroups) + 0x10 * i);
        for (int i = 0; i < At(At(Enums)); i++) Add(At(Enums) + 4 + 12 * i);
        return found;
    }

    /// <summary>
    /// Puts commands of another graph into this one, each in place of the command of that name if there is one. Where
    /// such a command still holds what the game's own does (a mod that puts a choice in front of it), this graph's
    /// command stays in that place; without <paramref name="game"/> all of it is put in. Returns the new graph;
    /// <paramref name="left"/> gets the commands that need something this code does not carry over.
    /// </summary>
    public AnimationGraph With(AnimationGraph from, IEnumerable<string> commands, AnimationGraph? game, List<string> left)
    {
        var addition = new Addition(this, from);
        foreach (string command in commands) if (!addition.Try(command, game)) left.Add(command);
        return Read(addition.Build());
    }

    private sealed class Addition(AnimationGraph to, AnimationGraph from)
    {
        private const int Unset = -1;

        // What goes in, by section; offsets into the additions themselves are kept apart until the places are known
        private readonly List<(int Source, byte[] Head, byte[] Body, int[] Pointers)> _nodes = [];
        private readonly Dictionary<int, int> _nodeOf = [], _syncOf = [], _eventOf = [];
        private readonly List<byte[]> _syncs = [], _syncValues = [];
        private readonly List<(byte[] Data, List<(int At, bool Short)> Pointers)> _events = [];
        private readonly List<int> _syncIndices = [];
        private readonly Dictionary<string, int> _texts = new(StringComparer.Ordinal);
        private readonly MemoryStream _newTexts = new();
        private readonly List<(string Name, uint Flags, byte[] Value)>[] _parameters = [.. to._parameters.Select(p => p.ToList())];
        private readonly SortedDictionary<string, byte[]> _commands = new(StringComparer.Ordinal);
        private readonly Dictionary<string, int> _roots = new(StringComparer.Ordinal);

        private static void Set32(byte[] d, int at, uint value) => BinaryPrimitives.WriteUInt32LittleEndian(d.AsSpan(at), value);
        private static void Set16(byte[] d, int at, int value) => BinaryPrimitives.WriteUInt16LittleEndian(d.AsSpan(at), checked((ushort)value));
        private static uint Get32(byte[] d, int at) => BinaryPrimitives.ReadUInt32LittleEndian(d.AsSpan(at));

        public bool Try(string command, AnimationGraph? game)
        {
            int at = HeaderSize + CommandSize * from._commands[command], root = from.RootOf(command);
            bool replaces = to._commands.ContainsKey(command);
            byte[]? keep = replaces && game is not null && game._commands.ContainsKey(command) ? game.Print(game.RootOf(command)) : null;
            bool Kept(int node) => keep is not null && from.Print(node).AsSpan().SequenceEqual(keep);

            var needed = new List<int>();
            var seen = new HashSet<int>();
            var next = new Stack<int>([root]);
            while (next.TryPop(out int node)) {
                if (!seen.Add(node) || Kept(node)) continue;
                if (!Carries(node)) return false;
                needed.Add(node);
                foreach (var (_, entry, size) in from.Links(node)) next.Push(from.At(entry + size - 4));
            }
            if (!replaces && from.U32(at + 4) != 0) return false;   // the new command has tags

            foreach (int node in needed) if (!_nodeOf.ContainsKey(node)) {
                _nodeOf[node] = to.Nodes + _nodes.Count;
                _nodes.Add((node, [], [], []));
            }
            int Target(int node) => Kept(node) ? to.RootOf(command) : _nodeOf[node];
            foreach (int node in needed) if (_nodes[_nodeOf[node] - to.Nodes].Head.Length == 0) _nodes[_nodeOf[node] - to.Nodes] = Copy(node, Target);

            _roots[command] = Target(root);
            if (!replaces) {
                byte[] head = from._d.AsSpan(at, CommandSize).ToArray();
                Set32(head, 0, (uint)TextAt(command));
                Set16(head, 0x2C, _roots[command]);
                _commands[command] = head;
            }
            return true;
        }

        private bool Carries(int node)
        {
            var type = from.TypeOf(node);
            var shape = ShapeOf(type);
            int head = from.NodeAt(node), body = from.BodyOf(node);
            if (!shape.Known || from.U32(head + 4) != 0 || from.U16(head + 0x0E) != 0 || from.U16(head + 0x12) != 0) return false;
            bool Plain(int at) => from.U32(at) >> 30 != 3;   // not the value of a controller
            if (shape.Values.Any(v => !Plain(body + v.At))) return false;
            if (type == Node.BoneBlender && from.U32(body) >> 31 == 0 && !to.HasBoneGroup(from.Text(from.U32(body + 4)))) return false;
            foreach (var (group, entry, _) in from.Links(node)) {
                if (group is Group.Transition || ConditionsOf(type, group).Any(c => !Plain(entry + c.At))) return false;
            }
            return true;
        }

        private (int, byte[], byte[], int[]) Copy(int node, Func<int, int> target)
        {
            var type = from.TypeOf(node);
            var shape = ShapeOf(type);
            int start = from.BodyOf(node);
            byte[] head = from._d.AsSpan(from.NodeAt(node), NodeSize).ToArray(), body = from._d.AsSpan(start, from.BodySize(node)).ToArray();

            foreach (var (at, kind) in shape.Values) Value(body, at, kind);
            foreach (int at in shape.Texts) Set32(body, at, (uint)TextAt(from.Text(Get32(body, at))));
            if (type == Node.Event) Set32(body, 0, (uint)Event((int)Get32(body, 0)));
            var links = from.Links(node);
            var pointers = new int[links.Count];
            var done = new HashSet<int>();
            for (int i = 0; i < links.Count; i++) {
                var (group, entry, size) = links[i];
                pointers[i] = entry - start;
                if (!done.Add(entry)) continue;
                if (from.IsDefault(type, links, i)) Set32(body, entry - start + 4, (uint)TextAt(from.Text(from.U32(entry + 4))));
                else foreach (var (at, kind) in ConditionsOf(type, group)) Value(body, entry - start + at, kind);
                Set32(body, entry - start + size - 4, (uint)target(from.At(entry + size - 4)));
            }

            Set16(head, 0x0C, to.At(CalcCount));
            if (head[2] > 0) {
                Set16(head, 0x10, (to.At(Syncs) - to.At(SyncIndices)) / 4 + _syncIndices.Count);
                foreach (int sync in from.SyncsOf(node)) _syncIndices.Add(Sync(sync));
            }
            return (node, head, body, pointers);
        }

        /// <summary>Turns the number of a parameter, or the offset of a text, of the other graph into this one's.</summary>
        private void Value(byte[] data, int at, Kind kind)
        {
            uint flags = Get32(data, at);
            if (flags >> 31 != 0) Set32(data, at, flags & 0xFFFF0000 | (uint)Parameter(kind, (int)(flags & 0xFFFF)));
            else if (kind == Kind.String) Set32(data, at + 4, (uint)TextAt(from.Text(Get32(data, at + 4))));
        }

        private int Parameter(Kind kind, int index)
        {
            var (name, flags, value) = from._parameters[(int)kind][index];
            var mine = _parameters[(int)kind];
            int known = mine.FindIndex(p => p.Name == name);
            if (known >= 0) return known;
            if (kind == Kind.String) {
                value = [.. value];
                Set32(value, 0, (uint)TextAt(from.Text(Get32(value, 0))));
            }
            mine.Add((name, flags, value));
            return mine.Count - 1;
        }

        private int TextAt(string text)
        {
            if (_texts.Count == 0) {
                var old = to._d.AsSpan(to.At(Strings));
                for (int at = 0; at < old.Length;) {
                    int length = old[at..].IndexOf((byte)0);
                    _texts.TryAdd(Encoding.UTF8.GetString(old.Slice(at, length)), at);
                    at += length + 1;
                }
            }
            if (_texts.TryGetValue(text, out int found)) return found;
            _texts[text] = found = to.At(StringSize) + (int)_newTexts.Length;
            _newTexts.Write(Encoding.UTF8.GetBytes(text + '\0'));
            return found;
        }

        private int Sync(int sync)
        {
            if (_syncOf.TryGetValue(sync, out int known)) return known;
            int at = from.At(Syncs) + SyncSize * sync;
            byte[] values = from._d.AsSpan(from.At(at + 4), from.SyncValues(sync)).ToArray();
            Value(values, 0, Kind.Float);
            if (values.Length == 24) Value(values, 8, Kind.Float);
            _syncs.Add(from._d.AsSpan(at, SyncSize).ToArray());
            _syncValues.Add(values);
            return _syncOf[sync] = to.At(SyncCount) + _syncs.Count - 1;
        }

        private int Event(int number)
        {
            if (_eventOf.TryGetValue(number, out int known)) return known;
            int start = from.At(from.At(EventOffsets) + 4 * number);
            var pointers = from.EventPointers(start);
            int end = start + 8;
            foreach (int record in from.EventRecords(start)) end = Math.Max(end, record + 0x1C);
            var values = new Dictionary<int, Kind>();
            foreach (var (at, isShort) in pointers) {
                if (!isShort) {
                    end = Math.Max(end, from.At(at) + 4 + 4 * from.At(from.At(at)));
                    continue;
                }
                int value = (int)(from.U32(at) & 0xFFFFFF);
                values[value] = EventKind(from.U32(at));
                end = Math.Max(end, value + (values[value] == Kind.Vector ? 16 : 8));
            }
            byte[] data = from._d.AsSpan(start, Math.Min(end, from.At(Transitions)) - start).ToArray();
            foreach (int record in from.EventRecords(start)) Set32(data, record - start, (uint)TextAt(from.Text(from.U32(record))));
            foreach (var (at, kind) in values) Value(data, at - start, kind);
            foreach (var (at, isShort) in pointers) Set32(data, at - start, from.U32(at) - (uint)start);   // from the event's start
            _events.Add((data, [.. pointers.Select(p => (p.At - start, p.Short))]));
            return _eventOf[number] = to.At(EventCount) + _events.Count - 1;
        }

        public byte[] Build()
        {
            var inserts = new List<(int At, byte[] Data)>();
            int nodesEnd = to.At(EventOffsets), eventsEnd = nodesEnd + 4 * to.At(EventCount), syncsEnd = to.At(Syncs) + SyncSize * to.At(SyncCount);

            // The commands are in the order of their names
            string[] old = [.. to._commands.OrderBy(c => c.Value).Select(c => c.Key)];
            static int Order(string a, string b) => Encoding.UTF8.GetBytes(a).AsSpan().SequenceCompareTo(Encoding.UTF8.GetBytes(b));
            foreach (var (name, head) in _commands.OrderBy(c => c.Key, Comparer<string>.Create(Order))) {
                int before = old.TakeWhile(o => Order(o, name) < 0).Count();
                inserts.Add((HeaderSize + CommandSize * before, head));
            }
            byte[] heads = [.. _nodes.SelectMany(n => n.Head)], bodies = [.. _nodes.SelectMany(n => n.Body)];
            byte[] eventOffsets = new byte[4 * _events.Count], events = [.. _events.SelectMany(e => e.Data)];
            byte[] syncs = [.. _syncs.SelectMany(s => s)];
            inserts.Add((nodesEnd, heads));
            inserts.Add((eventsEnd, eventOffsets));
            inserts.Add((to.At(SyncIndices), bodies));
            inserts.Add((to.At(Syncs), [.. _syncIndices.SelectMany(BitConverter.GetBytes)]));
            inserts.Add((syncsEnd, syncs));
            inserts.Add((to.At(StateTransitions), [.. _syncValues.SelectMany(v => v)]));
            inserts.Add((to.At(Transitions), events));
            byte[] parameters = ParameterTable();
            int oldParameters = to.At(Layers) - to.At(Parameters);
            // The table is replaced; what it grew by is counted at its end
            inserts.Add((to.At(Layers), new byte[parameters.Length - oldParameters]));
            inserts.Add((to._d.Length, _newTexts.ToArray()));

            // Everything at or behind an insert moves; an insert's own place is in front of what it pushes back.
            int New(int at)
            {
                int moved = 0;
                foreach (var (from, data) in inserts) if (from <= at) moved += data.Length;
                return at + moved;
            }
            int PlaceOf(byte[] data)
            {
                int place = 0;
                foreach (var (from, bytes) in inserts) {
                    if (ReferenceEquals(bytes, data)) return from + place;
                    place += bytes.Length;
                }
                return Unset;
            }

            byte[] result = new byte[to._d.Length + inserts.Sum(i => i.Data.Length)];
            int read = 0, write = 0;
            foreach (var (from, data) in inserts) {
                to._d.AsSpan(read, from - read).CopyTo(result.AsSpan(write));
                write += from - read;
                read = from;
                data.CopyTo(result, write);
                write += data.Length;
            }

            foreach (var (at, isShort) in to.Offsets()) {
                uint value = to.U32(at);
                Put(result, New(at), New((int)(isShort ? value & 0xFFFFFF : value)), isShort ? value : null);
            }
            foreach (var (name, root) in _roots) {
                if (to._commands.TryGetValue(name, out int command)) Set16(result, New(HeaderSize + CommandSize * command) + 0x2C, root);
            }
            parameters.CopyTo(result, New(to.At(Parameters)));

            int head1 = PlaceOf(heads), body1 = PlaceOf(bodies);
            foreach (var (source, head, body, pointers) in _nodes) {
                Put(result, head1 + 8, body1);
                int first = body1 + ShapeOf(from.TypeOf(source)).Size + 12;
                for (int i = 0; i < pointers.Length; i++) Put(result, first + 4 * i, body1 + pointers[i]);
                head1 += head.Length;
                body1 += body.Length;
            }
            int sync1 = PlaceOf(syncs), value1 = New(to.At(StateTransitions)) - _syncValues.Sum(v => v.Length);
            foreach (byte[] values in _syncValues) {
                Put(result, sync1 + 4, value1);
                sync1 += SyncSize;
                value1 += values.Length;
            }
            int offset1 = PlaceOf(eventOffsets), event1 = PlaceOf(events);
            foreach (var (data, pointers) in _events) {
                Put(result, offset1, event1);
                foreach (var (at, isShort) in pointers) {
                    uint value = Get32(data, at);
                    Put(result, event1 + at, event1 + (int)(isShort ? value & 0xFFFFFF : value), isShort ? value : null);
                }
                offset1 += 4;
                event1 += data.Length;
            }

            Set32(result, CommandCount, (uint)(to.At(CommandCount) + _commands.Count));
            Set32(result, NodeCount, (uint)(to.Nodes + _nodes.Count));
            Set32(result, EventCount, (uint)(to.At(EventCount) + _events.Count));
            Set32(result, SyncCount, (uint)(to.At(SyncCount) + _syncs.Count));
            Set32(result, StringSize, (uint)(to.At(StringSize) + _newTexts.Length));
            return result;
        }

        private static void Put(byte[] data, int at, int offset, uint? keepTop = null)
        {
            if (keepTop is null) Set32(data, at, (uint)offset);
            else if (offset > 0xFFFFFF) throw new InvalidDataException("The combined animation graph is too large for its events.");
            else Set32(data, at, keepTop.Value & 0xFF000000 | (uint)offset);
        }

        private byte[] ParameterTable()
        {
            using var table = new MemoryStream();
            void Write(uint value) => table.Write(BitConverter.GetBytes(value));
            int first = 0, place = 0;
            for (int k = 0; k < 6; k++) {
                Write((uint)(_parameters[k].Count | first << 16));
                Write((uint)place);
                first += _parameters[k].Count;
                place += ValueSizes[k] * _parameters[k].Count;
            }
            foreach (var (name, flags, _) in _parameters.SelectMany(p => p)) Write(flags | (uint)TextAt(name));
            foreach (var (_, _, value) in _parameters.SelectMany(p => p)) table.Write(value);
            return table.ToArray();
        }
    }

    private bool HasBoneGroup(string name) => Enumerable.Range(0, At(BoneGroupCount)).Any(i => Text(U32(At(BoneGroups) + 0x10 * i + 4)) == name);

    public byte[] Data => _d;
}
