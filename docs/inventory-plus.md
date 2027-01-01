# Inventory+

## Move and stretch the inventory's panels

Open the inventory, then **F1 → Game → Inventory → Layout → Edit with the mouse**. Every panel you can edit gets a frame.

- Drag a panel to move it. Drag an edge or corner to stretch it. Hold **Shift** to keep its shape.
- **Undo** (or **Ctrl+Z**) takes back the last change. **Reset panel** puts the selected panel back, **Reset all** every panel.
- Type a name and press **Save**. A name that another layout has is only replaced after a question. **Done** or **Esc** leaves the editor. Leaving or picking another layout asks first if something is not saved.
- Pick another layout, or **Game's own**, in the editor or with **Layout** on *Game › Inventory*. It changes at once.

The sort and item menus have a frame while they are open. While the new armor screen is up, the item grid under it is in its own place. Layouts are text files in the `layouts` folder of your save profile, so you can copy or share them. The game's own positions are never overwritten: **Game's own** is the original inventory. Turning **Inventory+** off also shows the original.

## New inventory screens

Turn on **F1 → Game → Inventory → New inventory screens**. This option is off by default. It changes all nine tabs together. Press **R3** to switch between the new screens and the game's own inventory. **L** and **R** change tabs.

On **Materials** and the other item tabs, press **Ctrl+F** or click **Find** at the top right. Type part of a name to narrow the list. **Enter** keeps the results and returns the keyboard to the game. Press **B**, right-click or change tabs to clear the search. Results follow the game's sort order. On Materials, the right stick scrolls through matching rows. Tapping Left Ctrl by itself opens Look mode on release.

- **Bows, Shields and Weapons** show equipment alongside Link. Fused gear uses the game's combined name and picture. Select a fused weapon to see the original weapon's name and base damage below the attached material. Attack bonuses are shown separately. The first time the game draws a new combination, Inventory+ saves its picture in the profile cache for later visits.
- **Materials** and **Food** show the game's description of the item in hand, below what it is good for.
- **Materials** lets you hold the right stick up or down to scroll quickly through rows, or move it left or right to turn the model. Fast scrolling stops at the first and last rows. **ZL** and **ZR** jump by type. Choose **Hold** to see Link carrying the items alongside the grid. Press **A** to add another and **X** to put one back.
- **Food** shows a picture and the meal's effects. Extra hearts and gloom repair show how many hearts, and stamina shows its wheels; other effects show their strength and time. **Zonai Devices** lets you turn the device itself, also while you take devices out.
- **Key Items** shows the abilities you have unlocked before the items in your pouch. The Travel Medallion, Light of Blessing and Sage's Will have animated icons. Items without a model use a picture.
- **System** opens the game's own dialogs for actions such as saving, loading and changing options. Press **B** to return.

Inventory+ starts loading item data, icons and fonts when the save opens. It reads your current inventory again while you use it, so sorting or using an item updates the list.

## Themes and a picture for the new screens

With **New inventory screens** on, **F1 → Game → Inventory** has the group **Look of the inventory screens**:

- **Inventory theme:** **Default** is the game's cream on dark green. **Light** is dark text on near white. **Same as this menu** follows the settings menu's theme, your own menu colors included. **Custom** uses the three colors below it: **Background**, **Text** and **Accent**. Changing one of them switches to Custom.
- **Background image:** a picture of your own behind Link and the items. Put PNG, JPG, BMP or TGA files in the `backgrounds` folder next to `totk.exe`, press **Reload list** and pick one. The settings menu's background uses the same folder, but each has its own choice.
- **Fade the picture:** how far the picture goes into the theme's background color. Raise it when the text is hard to read.

Every theme but the default also covers most of the world behind Link with its background color, so that the text can be read. The game's own inventory (**R3**) keeps its look.

## The new armor screen

With **New inventory screens** on, open the inventory's Armor tab. Link stands in the middle and wears what you flip to. Beside him are your other pieces, in three rows at the height they are worn: head, body and legs. The panels of the game's own inventory are out of the picture while the screen is up.

| Pad | Mouse | What it does |
|---|---|---|
| Left / right | click a piece or an arrow, wheel | the next piece of the row, on Link at once; hold to keep going |
| Up / down | | head, body or legs |
| A | click the key | wear what Link shows; on a piece he already wears, take it off |
| X | click the key | whole outfits, and back to single pieces |
| Y or Ctrl+F | click the key | find |
| L3 | | Look mode, to look closer; left and right still flip |
| Right stick | | turn Link; he faces you again the next time |
| ZR / ZL | | the next pose and the one before; hold to go on, both together for the normal stance |
| R3 | | the game's own grid, and back |
| B | right button | close the inventory, or leave whole outfits or find |

- What you flip to stays on while you go on to another row, so you can put an outfit together piece by piece. Nothing is equipped until you press **A**. With nothing else tried on, **A** takes off the worn piece in hand, though not in the moment after you put a piece on, so a double press is safe. **A** never undresses a whole outfit. Closing the inventory or changing the tab drops what you did not wear.
- A green check marks the pieces you wear. A picture carries the signs of everything the piece does. Below are the name, stars, defence and all effects of the piece in hand; a gold **2** or **3** after an effect says how many of your three pieces give it. On the right are the signs of everything the outfit does together, its defence, how that compares with what you wear now, and the set bonus if the three pieces earn one.
- Pieces are sorted by series, your favorites from the settings menu first.
- **Whole outfits** lists your saved outfits first when **Armor sets** is on, then every series you own two or more parts of, with your most upgraded pieces. If **Your own mix** includes two pieces from the same series, move one step right to try that set when it’s in the list. **X** goes back to single pieces with the outfit still on Link, so you can change one part of it. **B** goes back to what you had before. A saved outfit goes on exactly as you saved it: a slot it leaves empty is emptied, while a slot whose piece you no longer have stays as it is.
- **Find** goes through the effects your armor has: left and right pick one, and the rows keep only the pieces with it. From the keyboard you can also type a name, a series or an effect. Shortened words like `clmb bts` find Climbing Boots, and longer words allow one wrong letter. **A** or Enter keeps the search, **B** shows everything again.
- A costume that dresses all three parts goes on alone: flipping to one takes the other pieces you try on off, and the other way round.
- **Poses** are the ones of the Purah Pad's selfie camera, and with ZGW also those of its pose wheel. The chosen pose stays while you flip pieces, turn Link or look closer, and he takes it again when you come back to the tab. On the other tabs and after the screen he stands as the game has him.
- With several copies of a piece in different dyes, the screen shows it once, in the dye of the copy **A** puts on. To pick another copy or to use a piece the game keeps in no part, press **R3** for the game's grid. The game remembers which of the two you used last until you quit.

The letters and signs are the game's own, in the game's language, and the pictures and names are those of the game or the mod you play, ZGW's included. A name with a letter the game's font lacks is written in the menu's font. The inventory camera, **Try on armor** and **Armor sets** can stay off.

### Armor that comes apart

ZGW's armor can hide a part of one piece when another piece needs the room: 68 tops lose a skirt, belt or similar for some leg armor, and Zant's Helmet, the Kokiri Cloak and the Flame Breaker Helmet lose a part for some tops. Nothing is damaged, and the part is back once you change the other piece. Under the name of the piece in hand, two lines tell you about it:

- **Hidden with these legs** (or **this top**): the parts that go with what Link shows now.
- **Hidden with 12 of your leg pieces**: nothing is hidden now; this many pieces you own would do it.
- **Hidden on** another piece: the piece in hand hides these parts of it. With whole outfits, the first piece that loses a part is named.
- **Stays**: what is left of the piece.

What hides what is read from your own ZGW files, so it follows the mod. The words for the parts come with the port and were made for ZGW 1.0.8; a piece a later version adds shows no lines until it is added here.

## Try armour on

Turn on **F1 → Game → Inventory → Try on armor**. On the Armor tab, Link shows the piece under the cursor once the cursor has rested on it for a moment. The new armor screen does this by itself, without the rest of this section: it keeps what you try on without pins. **R3** goes from it to the game's grid.

- Nothing is equipped until you choose it. Your defence, effects and save stay as they are.
- Moving to another piece or tab, or closing the inventory, brings your own outfit back.
- **ZL** in the grid pins the piece under the cursor: it stays on Link while you try others, one pin for each of head, body and legs. **ZL** on the pinned piece lets it go, and holding **ZL** lets all go. Pins stay on in the other tabs, so you can match weapons and shields, and end when the inventory closes.
- **ZR** equips everything you pinned at once, in the very copies you pinned, dyes included. A slot without a pin keeps its piece. Pinning alone equips nothing, and **A** equips the piece under the cursor, as always. With **Armor sets** on, its *outfit before* key takes the pinned outfit off again. The blue marks of worn pieces in the grid and the effect list follow at once, also when you put a saved set on while the inventory is open.
- Hold **ZR** to save the outfit you built as a set without putting it on (needs **Armor sets**). It takes the pinned pieces and, for a slot without a pin, the piece you wear, and goes to the first empty set. An outfit you saved before is not saved twice: the message names the set that holds it. The pins stay, so you can go on trying. Sets remember pieces, not dyes.
- A costume that fills all three slots covers the pins while the cursor is on it. A pinned costume steps back while you try another piece, but **ZR** equips the costume, which needs all three slots. A costume and pieces cannot be pinned together: the newest pin stays, so what you see on Link is what **ZR** equips or saves. If you wear one yourself, a piece you try on shows over it, though equipping the piece takes the whole costume off. A piece for the same slot as the costume you wear does not show.
- A piece shows in the dye of the copy under the cursor.

With **Inventory camera** on, the camera frames the piece Link has on by its own size: closer for a circlet, further back for a long robe. **Head**, **Body** and **Leg armor zoom** and **height** adjust each kind of piece to taste. If a piece cannot be measured, the camera falls back to a fixed shot of that part of the body.

## Look mode

With **Inventory camera** on, press **L3** (Left Ctrl) in the inventory. The panels and the key guide go, Link moves to the middle of the picture, and the pad is the camera's:

| Pad | Mouse | What it does |
|---|---|---|
| Right stick | drag with the left button | turn and tilt |
| Left stick | drag with the right button | move the view |
| ZL / ZR | wheel | zoom out and in |
| D-pad, L / R | | the next item or tab, as always |
| X | | the item's own shot (in the new armor screen: the head, body or legs) or the whole of Link |
| Y, held | | what you wear now, to compare with what you try on |
| R3 | | the camera's own view again |
| L3 | | leave and keep this view; closing the inventory keeps it too |
| B | | leave and go back to the view from before |

A view you keep is a change on top of each shot: the same side, height and closeness for every item and tab, on the shot you chose with **X**, also with the panels back and the next time you open the inventory. It lasts until **R3** in Look mode or until you quit the game. The keys show for a few seconds after each button.

The free pointer in menus, and with it dragging, is for game 1.4.3. On 1.2.1 the mouse moves the right stick, so moving it turns Link, and the wheel zooms on both.

## Dye your outfit from the menu

Load a save, open **F1 → Game → Gear** and go to **Dye outfit**. Pick a dye for the **Whole outfit**, or for **Head**, **Body** and **Legs** apart. **Default** takes the dye off.

- It is free and needs no materials or dye shop.
- The dye belongs to the very copy Link wears and is saved with your game, like one from the shop in Hateno Village. The shop shows it and can change it again.
- A row says so when nothing is worn there or the game has no dyes for the piece.

With ZGW, **ZGW colors** below it changes skin, hair, eyes and nails. These are the colours of ZGW's Advanced Customisation in the dye shop, in the same place in the save, so both menus show the same choice. **Change for** picks who gets the colour:

- **All outfits** sets the colour every outfit shares. If the clothes you wear had a colour of their own, they go back to the shared one.
- **This outfit only** gives the pieces worn now a colour of their own. ZGW keeps one per piece for all its upgrade levels.
- **Use the shared colors** takes the own colours of the worn pieces off again.

## Show other armor

Load a save, open **F1 → Game → Gear** and turn on **Show other armor** under **Armor look**, then pick a piece for **Head**, **Body** and **Legs**. Link shows the pieces you picked and keeps the defense, effects and set bonus of the armor he wears.

- The lists have the armor in your inventory. **What Link wears** leaves a part as it is, and **Nothing** shows it bare.
- A piece the game can dye has a dye row of its own. The color belongs to the look; the piece in your inventory keeps its own.
- Change your armor as always. The new pieces show for a moment, then the look goes on again. The same happens after loading a save.
- A costume that covers the whole body hides the other two picks. If Link wears one, its own part (mostly the head) stays, and the other two parts can show your picks.
- The inventory still shows the armor Link wears, so you can see what you change.
- Your save is not touched. The picks are kept in `armor-look.txt` in your save profile.

## Remove armor you do not want

With **New inventory screens** on, turn on **Allow removing armor** in **F1 → Game → Inventory**, under **Find armor**. Open a row of the list and choose **Remove** at a piece, then choose it again within five seconds. That copy is gone for good, and the game may not offer it again, so save first. A piece Link wears cannot be removed.

## Browse your armour

Load a save, then open **F1 → Game → Inventory** and turn on **New inventory screens**. The list of your armor is below it and works independently of **Armor sets**. If the game is paused before the first read, resume play briefly and reopen the menu.

- Each series has one row. The count includes duplicates. The second line shows the highest-ranked head, body and leg pieces in that order. A dash means the browser could not identify a piece for that slot.
- Select a row to see every copy, upgrade stars, defence and effects. **Favorite** pins it above the alphabetical list. The profile stores pins in `armor-favorites.txt`.
- **Find armor** searches the name, actor, series and effects. Use **Clear search** to reset it. **Complete sets only** requires three recognized slots. Use left and right on **Page** to move eight rows at a time.
- Pieces without a series get their own row by actor. The browser groups pieces by the game's series identifiers and reads slot assignments from RSDB pouch sorting tags. The suffixes `_Head`, `_Upper` and `_Lower` are display hints only when a tag is missing. Custom items with other names still appear. The complete-series count covers owned items only.

The browser and saved outfits read the active GameData armour list, up to 600 entries. Clean 1.2.1 defines 150 slots per copy. The tested ZGW data for both versions defines 600. The reader falls back to 150 if the table is unavailable. Browsing leaves equipment untouched. Wearing something from the new armor screen uses the same equipment update as saved outfits. Neither feature changes the save format. A saved outfit is a separate shortcut to pieces you already own. You can save 50 outfits and cycle the first nine.

## Planned work

1. **Armour storage and layout.** Verify the GameData arrays, game-side bounds, save round trips and behaviour when disabling expanded storage on both supported versions. Add mod filters, collection totals, missing-piece icons, dye-aware stacking and selectable classic, set, compact and wardrobe views.
2. **Equipment.** Remember each quick-select position. Add durability bars, damage and fuse breakdowns, comparisons, sorting, favourites, locks, junk marking and optional replacement on breakage.
3. **Camera.** Armour shots by the size of the piece, Look mode and poses are done. Add frame freeze, lighting, backgrounds, blur, grid and icon sizes and transparent capture.
4. **Wardrobe.** Trying a piece or a set on is done. Pinning pieces and equipping all pins is done, and so are the new armor screen and showing other armor than Link wears. Save trial outfits, preview dyes and add random outfits, thumbnails, cosmetic presets and per-item visibility.
5. **Automatic outfits.** Add priorities, delays and manual overrides for weather, temperature, movement, combat, riding and towns. Restore previous equipment when conditions end.
6. **Materials and cooking.** Add favourites, recent items, recipe repetition and counts, meal sorting, upgrade reservations and bulk selling.

Keep features individually configurable under Inventory+. Preserve preferences when the master switch is off.
