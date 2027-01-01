// Checks the code that combines the player's animation files of several mods (tools/tkformats/AnimationGraph.cs,
// AnimationFile.cs, AnimationMerge.cs) on the decompressed files of the game and of mods: AS/Player.root.asb.zs and
// Model/Player_Animation.anim.bfres.zs, zstd removed. They come from your own game; keep them under build/.
//
//   dotnet run -c Release --project tests/animation_check -- <game file> [<mod file>...] [--out <merged file>]
//
// All files of one call are of one kind, mods lowest first.
// - an animation file is read, written and read again: every animation must be the same, and the game's own name table
//   must come out as the game has it, so the game finds each animation;
// - a graph that gets a command of another one must keep every other command as it was;
// - with mods, every command or animation that one mod alone changed must be in the merged file as that mod has it, and
//   nothing may be there that no file had. The merge is then done again with the merged file as a mod: nothing changes.
using System.Buffers.Binary;
using System.Diagnostics;
using TotkFormats;

string? output = null;
var files = new List<string>();
for (int i = 0; i < args.Length; i++) {
    if (args[i] == "--out" && i + 1 < args.Length) output = args[++i];
    else files.Add(args[i]);
}
if (files.Count == 0) {
    Console.Error.WriteLine("usage: animation_check <game file> [<mod file>...] [--out <merged file>]");
    return 2;
}

int failures = 0;
void Check(bool ok, string what)
{
    if (ok) return;
    if (++failures <= 20) Console.WriteLine($"FAIL: {what}");
}
bool Refused(Action read)
{
    try {
        read();
        return false;
    }
    catch (InvalidDataException) {
        return true;
    }
}

byte[][] data = [.. files.Select(File.ReadAllBytes)];
byte[] gameFile = data[0];
byte[][] mods = data[1..];
var clock = Stopwatch.StartNew();
AnimationMerge.Result? merged = null;
if (gameFile.AsSpan(0, 4).SequenceEqual("FRES"u8)) Animations();
else Graphs();
if (output is not null && merged is not null) File.WriteAllBytes(output, merged.Data);
Console.WriteLine(failures == 0 ? $"all checks passed in {clock.ElapsedMilliseconds} ms" : $"{failures} checks failed");
return failures == 0 ? 0 : 1;

void Report(string what) => Console.WriteLine($"merged: {what}, {merged!.Carried} carried over, {merged.Conflicts} conflicts, "
    + $"left out: {(merged.Left.Count == 0 ? "none" : string.Join(", ", merged.Left))}, {merged.Data.Length} bytes");

void Animations()
{
    var parsed = new List<AnimationFile>();
    for (int i = 0; i < data.Length; i++) {
        string name = Path.GetFileName(files[i]);
        var file = AnimationFile.Read(data[i]);
        byte[] written = file.Write();
        var again = AnimationFile.Read(written);
        Check(file.Same(again), $"{name}: the written file reads back differently");
        Check(written.AsSpan().SequenceEqual(again.Write()), $"{name}: writing twice gives two files");
        CheckNames(name, written, i == 0 ? gameFile : null);
        CheckPointers(name, written);
        Console.WriteLine($"{name}: {file.Skeletal.Count} skeletal and {file.Material.Count} material animations, {data[i].Length} -> {written.Length} bytes");
        parsed.Add(file);
    }
    Check(Refused(() => AnimationFile.Read(gameFile[..(gameFile.Length / 2)])), "half a file was read");
    if (mods.Length == 0) return;

    merged = AnimationMerge.Animations(gameFile, mods);
    var result = AnimationFile.Read(merged.Data);
    CheckNames("merged", merged.Data, null);
    CheckPointers("merged", merged.Data);
    foreach (bool material in new[] { false, true }) {
        Dictionary<string, string>[] all = [.. parsed.Select(f => f.Fingerprints(material))];
        var game = all[0];
        var mine = result.Fingerprints(material);
        foreach (string name in all.SelectMany(f => f.Keys).Concat(mine.Keys).Distinct()) {
            var own = game.GetValueOrDefault(name);
            var versions = all.Skip(1).Select(f => f.GetValueOrDefault(name)).ToArray();
            var changes = versions.Where(v => v is not null && own != v).ToArray();
            var want = changes.Length > 0 ? changes[^1] : versions.Any(v => v is null) ? null : own;
            mine.TryGetValue(name, out var got);
            Check(want is null ? got is null : want == got, $"merged: {name} is not the version it should be");
        }
    }
    Report($"{result.Skeletal.Count} skeletal and {result.Material.Count} material animations");
    Check(AnimationFile.Read(AnimationMerge.Animations(gameFile, [merged.Data]).Data).Same(result), "merging the merged file changes it");
}

// The name table, read as the game does: from the root, the bit each entry asks about picks the next one until the bits
// stop growing, and that entry has the name.
void CheckNames(string file, byte[] d, byte[]? like)
{
    int U(byte[] b, int at) => BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(at));
    foreach (int field in new[] { 0x60, 0x70, 0xC0 }) {
        int table = U(d, field);
        if (table == 0) continue;
        int count = U(d, table + 4);
        ReadOnlySpan<byte> Key(int i) => d.AsSpan(U(d, table + 16 + 16 * i) + 2, BinaryPrimitives.ReadUInt16LittleEndian(d.AsSpan(U(d, table + 16 + 16 * i))));
        for (int want = 1; want <= count; want++) {
            var key = Key(want);
            int from = -1, at = BinaryPrimitives.ReadUInt16LittleEndian(d.AsSpan(table + 12));
            while (U(d, table + 8 + 16 * at) is var bit && bit > from) {
                int side = bit >> 3 < key.Length ? key[^((bit >> 3) + 1)] >> (bit & 7) & 1 : 0;
                from = bit;
                at = BinaryPrimitives.ReadUInt16LittleEndian(d.AsSpan(table + 12 + 16 * at + 2 * side));
            }
            Check(at == want, $"{file}: looking up {System.Text.Encoding.UTF8.GetString(key)} finds another entry");
        }
        if (like is null) continue;
        int theirs = U(like, field);
        for (int i = 0; i <= count; i++) {
            Check(d.AsSpan(table + 8 + 16 * i, 8).SequenceEqual(like.AsSpan(theirs + 8 + 16 * i, 8)), $"{file}: entry {i} of a name table differs from the game's");
        }
    }
}

// Every pointer in the relocation table leads into the file, and the pointers the reader follows are all in it: with
// the listed ones set to zero, nothing may be left where the file's own were.
void CheckPointers(string file, byte[] d)
{
    int U(int at) => BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(at));
    int table = U(0x18), entries = table + 0x10 + 0x18 * U(table + 8), count = U(table + 0x10 + 20);
    var listed = new HashSet<int>();
    for (int i = 0; i < count; i++) {
        int at = U(entries + 8 * i), repeats = BinaryPrimitives.ReadUInt16LittleEndian(d.AsSpan(entries + 8 * i + 4)), side = d[entries + 8 * i + 6], gap = d[entries + 8 * i + 7];
        for (int r = 0; r < repeats; r++) for (int s = 0; s < side; s++) {
            int place = at + 8 * (r * (side + gap) + s);
            Check(listed.Add(place), $"{file}: pointer {place:x} is listed twice");
            long target = BinaryPrimitives.ReadInt64LittleEndian(d.AsSpan(place));
            Check(target > 0 && target < table, $"{file}: pointer {place:x} leads to {target:x}");
        }
    }
    int found = AnimationFile.Read(d).Pointers;
    Check(listed.Count == found, $"{file}: {listed.Count} pointers listed, {found} in use");
}

void Graphs()
{
    var game = AnimationGraph.Read(gameFile);
    AnimationGraph[] graphs = [.. mods.Select(AnimationGraph.Read)];
    Console.WriteLine($"{Path.GetFileName(files[0])}: {game.Commands.Count} commands, {game.Nodes} nodes, {game.ParameterCount} parameters");
    Check(Refused(() => AnimationGraph.Read(gameFile[..(gameFile.Length / 2)])), "half a graph was read");
    Check(game.With(game, [], game, []).Data.AsSpan().SequenceEqual(gameFile), "adding nothing changes the graph");

    // Every command of the game put into the game's own graph once more: all must come out the same.
    var skipped = new List<string>();
    var again = game.With(game, game.Commands, null, skipped);
    Check(game.Commands.All(c => again.SameCommand(c, game)), "a command put in again is another one");
    Console.WriteLine($"put in again: {game.Commands.Count - skipped.Count} commands, {again.Nodes - game.Nodes} nodes; {skipped.Count} need more than the code carries");
    if (mods.Length == 0) return;

    merged = AnimationMerge.Graphs(gameFile, mods);
    var result = AnimationGraph.Read(merged.Data);
    foreach (string command in graphs.SelectMany(g => g.Commands).Concat(result.Commands).Distinct()) {
        AnimationGraph[] changed = [.. graphs.Where(g => g.Commands.Contains(command) && !g.SameCommand(command, game))];
        if (merged.Left.Contains(command)) continue;
        if (changed.Length == 0) Check(result.SameCommand(command, game), $"merged: {command} differs from the game's, and no mod changed it");
        else if (changed.Length == 1) Check(result.SameCommand(command, changed[0]), $"merged: {command} is not as the one mod that changed it has it");
        else Check(changed.Any(c => result.SameCommand(command, c)) || changed.Any(c => c.Wraps(command, game)), $"merged: {command} is no mod's");
    }
    Report($"{result.Commands.Count} commands, {result.Nodes} nodes, {result.ParameterCount} parameters");
    Check(AnimationMerge.Graphs(gameFile, [merged.Data]).Data.AsSpan().SequenceEqual(merged.Data), "merging the merged graph changes it");
}
