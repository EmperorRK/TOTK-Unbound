using TkSharp.Core;
using TkSharp.Core.Models;
using TotkFormats;

namespace TotkTkMerge;

/// <summary>
/// Combines the files the game has only one of, which every mod that adds to them ships whole: the sound-link and
/// effect-link tables (SLink2/*.bslnk, ELink2/*.belnk), and the player's animation graph and animations.
/// </summary>
public static class SharedFiles
{
    private const string PlayerGraph = "AS/Player.root.asb", PlayerAnimations = "Model/Player_Animation.anim.bfres";

    /// <summary>What happened to one file: the result in words, or why the files could not be combined.</summary>
    public sealed record Outcome(string Canonical, int Mods, string Result, string? Error, string HighestSource);

    private const int ZsDictionary = 1;   // zs.zsdic, the one the game's own files of these kinds are packed with

    private static bool IsShared(TkChangelogEntry e) => e.Type is ChangelogEntryType.Copy && e.ArchiveCanonicals.Count == 0
        && (e.Canonical.StartsWith("SLink2/", StringComparison.Ordinal) && e.Canonical.EndsWith(".bslnk", StringComparison.Ordinal)
            || e.Canonical.StartsWith("ELink2/", StringComparison.Ordinal) && e.Canonical.EndsWith(".belnk", StringComparison.Ordinal)
            || e.Canonical is PlayerGraph or PlayerAnimations);

    /// <summary>
    /// Adds one changelog on top of <paramref name="changelogs"/> (lowest mod first) with each such file that two or more of
    /// them write, combined. TkMerger copies the highest changelog's file, which is then the combined one, and enters
    /// its size in the resource size table.
    /// </summary>
    public static List<Outcome> Combine(List<TkChangelog> changelogs, ITkRom rom)
    {
        var outcomes = new List<Outcome>();
        var files = new Dictionary<string, byte[]>(StringComparer.Ordinal);
        var top = new TkChangelog { BuilderVersion = 0, GameVersion = rom.GameVersion, Source = new CombinedFiles(files) };

        foreach (var group in changelogs.Where(c => c.Source is not null)
                     .SelectMany(c => c.ChangelogFiles.Where(IsShared).Select(e => (Entry: e, Source: c.Source!)))
                     .GroupBy(x => x.Entry.Canonical, StringComparer.Ordinal).Where(g => g.Count() > 1).ToArray()) {
            var highest = group.Last();
            string gamePath = rom.CanonicalToRelativePath(highest.Entry.Canonical, highest.Entry.Attributes);
            try {
                using var vanilla = rom.GetVanilla(gamePath, out _);
                if (vanilla.IsEmpty) throw new InvalidDataException("The game has no such file to compare with.");
                int? gameVersion = FileVersion(gamePath);
                var mods = new List<(byte[] Data, bool SameVersion)>();
                foreach (var (entry, source) in group) {
                    var (path, version) = SourcePath(entry, rom.GameVersion);
                    using var stream = source.OpenRead(path);
                    using var data = rom.Zstd.Decompress(stream);
                    mods.Add((data.Span.ToArray(), version is null || version == gameVersion));
                }

                var (file, result) = Merge(highest.Entry.Canonical, vanilla.Span.ToArray(), mods);
                bool packed = highest.Entry.Attributes.HasFlag(TkFileAttributes.HasZsExtension);
                using var compressed = packed ? rom.Zstd.Compress(file, ZsDictionary) : default;
                files["romfs/" + highest.Entry.Canonical] = packed ? compressed.Span.ToArray() : file;
                top.ChangelogFiles.Add(new TkChangelogEntry(highest.Entry.Canonical, ChangelogEntryType.Copy, highest.Entry.Attributes,
                    highest.Entry.ZsDictionaryId));
                outcomes.Add(new(highest.Entry.Canonical, group.Count(), result, null, ""));
            }
            // A damaged file can also show as a number or place out of range; the other files still have to be merged
            catch (Exception ex) when (ex is InvalidDataException or ArgumentException or IndexOutOfRangeException or OverflowException
                                           or KeyNotFoundException) {
                outcomes.Add(new(highest.Entry.Canonical, group.Count(), "", ex.Message, highest.Source.ToString() ?? ""));
            }
        }

        if (top.ChangelogFiles.Count > 0) changelogs.Add(top);
        return outcomes;
    }

    private static (byte[] File, string Result) Merge(string canonical, byte[] game, List<(byte[] Data, bool SameVersion)> mods)
    {
        if (canonical is PlayerGraph or PlayerAnimations) {
            byte[][] files = [.. mods.Select(m => m.Data)];
            var merged = canonical == PlayerGraph ? AnimationMerge.Graphs(game, files) : AnimationMerge.Animations(game, files);
            string left = merged.Left.Count == 0 ? "" : $"; not carried over: {string.Join(", ", merged.Left)}";
            return (merged.Data, $"{merged.Carried} changes added to one mod's file, {merged.Conflicts} where the higher mod won{left}");
        }
        var links = new XlinkMerge(Xlink.Read(game));
        foreach (var (data, sameVersion) in mods) links.Add(Xlink.Read(data), sameVersion);
        byte[] table = links.Result.Write();
        return (table, $"{links.Combined} entries changed by more than one of them, {links.Conflicts} values where the higher mod won");
    }

    /// <summary>
    /// Where a changelog keeps the file, and the file version in its name. A changelog can hold one per game version;
    /// the choice is TkMerger's (GetRelativeRomFsPath, GetBestVersion): the newest one the installed game is not older than.
    /// </summary>
    private static (string Path, int? Version) SourcePath(TkChangelogEntry entry, int gameVersion)
    {
        if (entry.Versions.Count == 0) return (Path.Combine("romfs", entry.Canonical), null);
        int version = entry.Versions.LastOrDefault(v => gameVersion >= v, entry.Versions[0]);
        return (Path.Combine("romfs", $"{entry.Canonical}{version}"), version);
    }

    /// <summary>The number in a file name such as slink2.Product.110.bslnk.zs.</summary>
    private static int? FileVersion(string path)
        => Path.GetFileName(path).Split('.').Select(part => int.TryParse(part, out int n) ? n : (int?)null).FirstOrDefault(n => n is not null);

    private sealed class CombinedFiles(Dictionary<string, byte[]> files) : ITkSystemSource
    {
        private static string Key(string path) => path.Replace('\\', '/');
        public Stream OpenRead(string relativeFilePath) => new MemoryStream(files[Key(relativeFilePath)], writable: false);
        public bool Exists(string relativeFilePath) => files.ContainsKey(Key(relativeFilePath));
        public ITkSystemSource GetRelative(string relativeSourcePath) => this;
    }
}
