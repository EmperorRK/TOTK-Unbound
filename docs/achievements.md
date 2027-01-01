# Achievements

53 goals that unlock while you play, on game versions 1.2.1 and 1.4.3. They are off by default: **F1 → Game → Achievements** (`achievements = 1`).

When one unlocks, a pop-up shows its name with the game's own picture, read from your files, and a chime sounds (`ach_sound`). The page lists all of them with how far the running game is.

## What counts

- **Each save profile has its own.** They are kept in `achievements.txt` in the profile's folder, for all its saves together. For a playthrough with its own achievements, create a [save profile](save-profiles.md). Within one profile the game's saves carry nothing that tells one playthrough from another.
- **What a loaded save has already reached is unlocked too.** One line says how many there were, instead of a pop-up for each.
- **Loading an older save takes nothing away.**
- **Nothing counts before Ultrahand.** The prologue gives Link full hearts and stamina.
- **Lock them all again** starts over. What the running game has reached unlocks again at once, so do it on the title screen before a new game.

## Cheats

While a cheat is on, nothing unlocks (`ach_pause_cheats = 1`). Cheats here are the switches on the Cheats page, changed damage, speed, stamina, gravity and durability, extra drops, free Autobuild, travel anywhere on the map, cheat files and spawned actors. What you reach meanwhile is marked *reached with a cheat* and stays locked until you reach it again without cheats, from an earlier save. With `ach_pause_cheats = 0` cheats do not matter.

A save edited or cheated on before achievements were on looks like any other save.

## Amiibo rewards

`ach_rewards = 1` (**Amiibo rewards** on the same page, off by default) gives items that otherwise come from amiibo for 35 of the achievements. No amiibo and no amiibo file is needed: the game has all of these items itself, and they go into your inventory the way a pickup does.

- **Each item comes once per playthrough.** The game remembers every item you have ever had; one you have had is not given, wherever it came from and even if you sold or broke it. If you load a save from before the reward, you get it again there.
- **Goals your save has already reached count,** so turning this on in an old save gives all their items, one per second.
- **Without room** for a weapon, bow or shield, a chest with it appears in front of you. If you leave it behind, the reward comes again after the next load. Weapons that wait come one chest at a time.
- **No reward while a cheat is on,** unless `ach_pause_cheats = 0`. The chests themselves do not count as a cheat.
- **Another playthrough in the same save profile** gets a reward when it reaches the goal itself.
- The outfits count as armor you own, also for *Royal Wardrobe*.

| Achievement | Reward |
|---|---|
| Leap into Hyrule | Hylian-Hood Fabric |
| Zonai Architect | Ancient-Sheikah Fabric |
| Fully Equipped Pad | Cap of Twilight, Tunic of Twilight, Trousers of Twilight |
| Wings of the Storm | Vah Medoh Divine Helm, Rito-Champion Fabric |
| Heart of the Mountain | Vah Rudania Divine Helm, Goron-Champion Fabric |
| Tide of Zora's Domain | Vah Ruta Divine Helm, Zora-Champion Fabric |
| Thunder over the Desert | Vah Naboris Divine Helm, Gerudo-Champion Fabric |
| Awakened Construct | Mirror of Twilight Fabric |
| Five Sages United | Champion's Leathers Fabric |
| Solemn Oaths | Goddess Fabric |
| Tears of the Dragon | Cap of Time, Tunic of Time, Trousers of Time |
| The Blade That Returned | White Sword of the Sky, Sword-Spirit Fabric |
| The End of the Demon King | Dusk Claymore, Demon King Fabric |
| Shrine Veteran | Cap of the Sky, Tunic of the Sky, Trousers of the Sky |
| Ancient Hero's Heir | Cap of the Hero, Tunic of the Hero, Trousers of the Hero |
| Depths Pathfinder | Majora's Mask Fabric |
| Dispelling the Darkness | Fierce Deity Mask, Fierce Deity Armor, Fierce Deity Boots |
| Cartographer of Hyrule | Sheik's Mask, Sheik Fabric |
| Full Satchel | Cap of the Wind, Tunic of the Wind, Trousers of the Wind |
| Hestu's Pride | Sword of the Hero, Pixel Fabric |
| Encore | Princess of Twilight Fabric |
| Well-Traveled Rider | Lon Lon Ranch Fabric |
| All's Well | Egg Fabric |
| The Bubbulfrogs' Friend | Bygone-Royal Fabric |
| Front-Page Reporter | King of Red Lions Fabric |
| Three-Headed Terror | Dusk Bow |
| Regicide | Fierce Deity Sword |
| Mane of the Beast | Biggoron's Sword |
| Farewell, Master Kohga | Bokoblin Fabric |
| Pride of the Monster-Control Crew | Gerudo-King Fabric |
| The Legendary Shield | Sea-Breeze Shield |
| Heart of a Hero | Sea-Breeze Boomerang |
| Full Charge | Tunic of Memories Fabric |
| Master Naturalist | Hyrule-Princess Fabric |
| Legend of the Kingdom | Princess Zelda Fabric |

## RecompLauncher

`ach_report = 1` tells RecompLauncher which achievements are unlocked. It is off by default and does something only when the launcher started the game. A notice on screen comes first.

The launcher is told the port's version, the unlocked achievements' ids, whether a save had them already, that a save was loaded, that a cheat was used, and the number of the picture shown at that moment. Nothing else: no save, no name, no path. It goes over a pipe on this PC; the port itself sends nothing over the internet, but the launcher may. The launcher shows achievements only for games whose list it knows, and it does not know this one yet.

## The list

### Story

| Achievement | How |
|---|---|
| Hand of Rauru | Get the Ultrahand ability on the Great Sky Island. |
| Echoes of Time | Get the Recall ability at the Temple of Time. |
| Leap into Hyrule | Get the paraglider from Purah at Lookout Landing. |
| Zonai Architect | Get the Autobuild ability in the Great Abandoned Central Mine. |
| Fully Equipped Pad | Get the Camera, Autobuild and the Travel Medallion. |
| Wings of the Storm | Clear the Wind Temple and receive the vow of Tulin, Sage of Wind. |
| Heart of the Mountain | Clear the Fire Temple and receive the vow of Yunobo, Sage of Fire. |
| Tide of Zora's Domain | Clear the Water Temple and receive the vow of Sidon, Sage of Water. |
| Thunder over the Desert | Clear the Lightning Temple and receive the vow of Riju, Sage of Lightning. |
| Awakened Construct | Clear the Spirit Temple and receive the vow of Mineru, Sage of Spirit. |
| Five Sages United | Receive the vows of all five Sages. |
| Solemn Oaths | Strengthen the vows of all five Sages with Sage's Wills. |
| Tears of the Dragon | Watch all 12 memories of the Dragon's Tears. |
| The Blade That Returned | Take back the Master Sword. |
| The End of the Demon King | Defeat Ganondorf and finish the main story. |

### Shrines, Lightroots and towers

| Achievement | How |
|---|---|
| Light of Blessing | Complete 4 shrines. |
| Shrine Seeker | Complete 25 shrines. |
| Shrine Veteran | Complete 75 shrines. |
| Ancient Hero's Heir | Complete all 152 shrines. |
| Into the Depths | Activate 10 Lightroots. |
| Depths Pathfinder | Activate 60 Lightroots. |
| Dispelling the Darkness | Activate all 120 Lightroots. |
| Cartographer of Hyrule | Activate all 15 Skyview Towers. |

### Exploration

| Achievement | How |
|---|---|
| Yahaha! | Earn 10 Korok Seeds. |
| Forest Friend | Earn 100 Korok Seeds. |
| Full Satchel | Earn 441 Korok Seeds, enough for every inventory slot. |
| Hestu's Pride | Earn all 1,000 Korok Seeds. Not needed for Legend of the Kingdom. |
| Encore | Bring all 4 Great Fairies out of their buds. |
| Well-Traveled Rider | Visit all 15 stables. |
| All's Well | Discover all 58 wells. |
| Spelunker | Collect 25 Bubbul Gems. |
| The Bubbulfrogs' Friend | Collect all 147 Bubbul Gems. |
| Front-Page Reporter | Finish every investigation for the Lucky Clover Gazette. |
| Stolen Technique | Learn the Earthwake technique from the Yiga Clan. |

### Combat

| Achievement | How |
|---|---|
| Construct Dismantler | Defeat a Flux Construct. |
| Bigger Fish | Defeat a Frox in the Depths. |
| Three-Headed Terror | Defeat a Gleeok. |
| Regicide | Defeat a King Gleeok. |
| Mane of the Beast | Defeat 5 Lynels. |
| Gloom Banisher | Defeat Phantom Ganon. |
| Farewell, Master Kohga | Defeat Master Kohga for the last time. |
| Echoes in the Dark | Win 4 rematches against temple bosses in the Depths. |
| Giant Slayer | Defeat 20 Taluses, Hinoxes and Moldugas in all. |
| Pride of the Monster-Control Crew | Earn all 6 monster medals. Not needed for Legend of the Kingdom. |

### Collection

| Achievement | How |
|---|---|
| The Legendary Shield | Get the Hylian Shield. |
| Heart of a Hero | Have 20 hearts. |
| Boundless Endurance | Fill the third stamina wheel: 15 fifths of a wheel. |
| Full Charge | Get all 48 Energy Wells. |
| Field Researcher | Register 100 entries in the Hyrule Compendium. |
| Master Naturalist | Register all 509 entries in the Hyrule Compendium. |
| Hyrule's Finest Chef | Cook 50 different recipes. |
| Royal Wardrobe | Own 50 different pieces of armor. |
| Legend of the Kingdom | Unlock every other achievement except the two that say otherwise. |
