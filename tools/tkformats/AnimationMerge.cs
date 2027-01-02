namespace TotkFormats;

/// <summary>
/// Combines the changes several mods make to the player's animation graph and to the player's animations. Each mod ships
/// the whole file, so its changes are where it differs from the game's. Mods come lowest first; where two change the
/// same thing in different ways, the higher one's stays.
/// </summary>
public static class AnimationMerge
{
    /// <summary>Carried: changes taken from the other mods. Conflicts: where a higher mod's change won. Left: commands not carried over.</summary>
    public sealed record Result(byte[] Data, int Carried, int Conflicts, IReadOnlyList<string> Left);

    /// <summary>
    /// Starts from the highest mod's graph, or from the highest one with layers or other tables of its own, and adds the
    /// commands the other mods added or changed.
    /// </summary>
    public static Result Graphs(byte[] gameFile, IReadOnlyList<byte[]> modFiles)
    {
        var game = AnimationGraph.Read(gameFile);
        AnimationGraph[] mods = [.. modFiles.Select(AnimationGraph.Read)];
        int first = Array.FindLastIndex(mods, m => m.HasOwnTables(game));
        if (first < 0) first = mods.Length - 1;

        var result = mods[first];
        var owner = Changed(result, game).ToDictionary(c => c, _ => first, StringComparer.Ordinal);
        var left = new List<string>();
        int carried = 0, conflicts = 0;
        for (int i = 0; i < mods.Length; i++) {
            if (i == first) continue;
            var take = new List<string>();
            foreach (string command in Changed(mods[i], game).Where(c => !mods[i].SameCommand(c, result))) {
                if (owner.TryGetValue(command, out int other) && !mods[i].Wraps(command, game)) {
                    conflicts++;
                    if (other > i) continue;
                }
                take.Add(command);
                owner[command] = i;
            }
            if (take.Count == 0) continue;
            int before = left.Count;
            result = result.With(mods[i], take, game, left);
            carried += take.Count - (left.Count - before);
        }
        return new(result.Data, carried, conflicts, left);
    }

    private static List<string> Changed(AnimationGraph mod, AnimationGraph game) => [.. mod.Commands.Where(c => !mod.SameCommand(c, game))];

    /// <summary>Takes each animation from the highest mod that changed it. One that a mod took out stays out unless another mod changed it.</summary>
    public static Result Animations(byte[] gameFile, IReadOnlyList<byte[]> modFiles)
    {
        var game = AnimationFile.Read(gameFile);
        AnimationFile[] mods = [.. modFiles.Select(AnimationFile.Read)];
        var result = mods[^1].Empty();
        int carried = 0, conflicts = 0;
        foreach (bool material in new[] { false, true }) {
            var original = Names(game);
            Dictionary<string, AnimationBlock>[] theirs = [.. mods.Select(Names)];
            foreach (string name in original.Keys.Concat(theirs.SelectMany(t => t.Keys)).Distinct(StringComparer.Ordinal)) {
                var own = original.GetValueOrDefault(name);
                AnimationBlock? chosen = null;
                int from = -1;
                for (int i = 0; i < mods.Length; i++) {
                    if (!theirs[i].TryGetValue(name, out var version) || own is not null && own.Same(version)) continue;
                    if (chosen is not null && !chosen.Same(version)) conflicts++;
                    (chosen, from) = (version, i);
                }
                if (chosen is null && theirs.All(t => t.ContainsKey(name))) chosen = own;
                if (chosen is null) continue;
                if (from >= 0 && from < mods.Length - 1) carried++;
                result.List(material).Add((name, chosen));
            }

            Dictionary<string, AnimationBlock> Names(AnimationFile file) => file.List(material).ToDictionary(a => a.Name, a => a.Head, StringComparer.Ordinal);
        }
        return new(result.Write(), carried, conflicts, []);
    }
}
