# Save profiles and manual history

Open **Companion → Saves → Save Profiles**. Create starts a new game. Copy duplicates the selected profile, including the album, compendium, Hero’s Path, game options and manual history. Switch selects the folder for the next launch. Close the game first. Switch away from a profile before renaming or permanently deleting it.

**Default** keeps the original `profile` folder. Named profiles live in `save-profiles/<name>` beside the executable. Names allow up to 32 ASCII letters, digits, spaces and `- _ . ( )`. Settings in the port’s `totk.ini` are shared. An explicit `--profile`, `TOTK_PROFILE_DIR` or `profile_dir` takes precedence over the selection.

From a source checkout, use the same operations with the Companion CLI. Replace the example install folder with yours.

```powershell
python -m installer.companion --install C:\Games\Unbound --profile-list
python -m installer.companion --install C:\Games\Unbound --profile-create Challenge
python -m installer.companion --install C:\Games\Unbound --profile-copy Default Practice
python -m installer.companion --install C:\Games\Unbound --profile-rename Practice Training
python -m installer.companion --install C:\Games\Unbound --profile-switch Training
python -m installer.companion --install C:\Games\Unbound --profile-delete Challenge
```

Use `totk.exe --save-profile Training` to select a profile for one launch.

## Manual checkpoints

In **F1 → Game → Saves**, enable **Retain manual saves** to archive unique copies of the manual slot in `save/<user>-manual-history` inside the profile. No automatic cleanup runs. Check disk space and delete individual entries in Companion as needed.

- F1 lists the newest 128 entries. Loading directly from F1 uses the quick load controls available on game version 1.4.3.
- Companion lists all entries. With the game closed, Restore backs up the current save and replaces the manual slot, preserving the autosaves.
- **Show manual history in Load screen** takes effect after a restart. The game reads six fixed rows. The latest two distinct earlier checkpoints appear in place of autosaves 05 and 04. Each row returns to the regular autosave when the game writes it. Disable the option and restart to show both original rows again. The archive never receives writes through those rows.

## Language options

In **F1 → System → Language**, enable **Pinyin search** to search Chinese item names by spelling or initials. For example, try `luyu` or `ly` for 鲈鱼. The lookup uses one Mandarin reading per character.

For a user-supplied Arabic or Hebrew pack, put its US English replacement resources in `lang/ar/romfs` or `lang/he/romfs` beside the game. Set `lang = ar` or `lang = he` and `rtl_text = 1` under `[language]`, then restart. Supply the game fonts required by your pack. Use logical text order. The runtime shapes the text between control tags in UTF-16LE messages inside host-decompressed archives. It also shapes [community menu translations](translating.md). Mixed-direction text uses a limited set of rules, so check numbers, punctuation and formatted strings in your pack.
