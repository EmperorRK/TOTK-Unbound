# Mods tab

**F1** opens the menu. A row marked ↳ belongs to the setting above it and shows only while that one is on.

[← previous tab](camera.md) · [All tabs](../settings-menu.md) · [next tab →](companion.md)

## Installed mods

| Row | ini key | Control | Default | What it does | GPU cost |
|---|---|---|---|---|---|
| **Installed mods** | | | | | |
| Mods list at start | [`mods_overlay`](../../totk.ini.example) | on/off | 1 | 1, the default: from the start through the title screen until 10 seconds into the game, the top right corner lists the switched-on mods in load order with the files each one serves, and in amber the ones the game could not use (the Mods tab says why). |  |
| Chest mimics | [`zgw_mimics`](../../totk.ini.example) | choice | normal | ZGW's treasure chests that turn out to be monsters: normal (as in ZGW), fewer (about half are taken out), more (some plain crates and barrels in the same areas become mimics too; real chests are never touched) or off (none). |  |
| **Memory** | | | | | |
| Extra texture heap | [`tex_heap_extra_mb`](../../totk.ini.example) | slider | 0 | Extra room in MiB (0 to 16384) for the heap the world's textures stream into, for HD texture packs. |  |
| Compress ASTC to BC3 | [`astc_bc`](../../totk.ini.example) | choice | 1 | With astc = gpu: re-encode the decoded ASTC textures to BC3, a quarter of the video memory, textures slightly blockier, 0 or 1. |  |
| Character | [`coop_character`](../settings.md#online-co-op) | choice | link | See the linked settings reference. |  |
| Co-op mode | [`coop_mode`](../settings.md#online-co-op) | choice | off | See the linked settings reference. |  |
| Room broker | [`coop_broker`](../settings.md#online-co-op) | row |  | See the linked settings reference. |  |
| Room code | [`coop_room_code`](../settings.md#online-co-op) | row |  | See the linked settings reference. |  |
| Server address | [`coop_host`](../settings.md#online-co-op) | row | 127.0.0.1 | See the linked settings reference. |  |
| Player limit | [`coop_player_limit`](../settings.md#online-co-op) | slider | 4 | See the linked settings reference. |  |
| Far loaded areas | [`coop_far_areas`](../settings.md#online-co-op) | slider | 3 | See the linked settings reference. |  |
| Room password | [`coop_password`](../settings.md#online-co-op) | row |  | See the linked settings reference. |  |
| Local-only host (127.0.0.1) | [`coop_local_only`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |  |
| Player name | [`coop_name`](../settings.md#online-co-op) | row | Player | See the linked settings reference. |  |
| Name color | [`coop_name_color`](../settings.md#online-co-op) | row | auto | See the linked settings reference. |  |
| Voice chat | [`coop_voice`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |  |
| Microphone gain | [`coop_mic_gain`](../settings.md#online-co-op) | slider | 100 | See the linked settings reference. |  |
| Auto gain | [`coop_agc`](../settings.md#online-co-op) | on/off | 1 | See the linked settings reference. |  |
| Compressor | [`coop_compressor`](../settings.md#online-co-op) | on/off | 1 | See the linked settings reference. |  |
| Voice activation | [`coop_activation`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |  |
| Voice threshold | [`coop_threshold`](../settings.md#online-co-op) | slider | 3 | See the linked settings reference. |  |
| Background noise gate | [`coop_gate`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |  |
| Proximity voice | [`coop_proximity`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |  |
| Shared progress (experimental) | [`coop_progress`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |  |
| Teammate rescue (experimental) | [`coop_rescue`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |  |
| Material trading (experimental) | [`coop_trading`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |  |
| Team | [`coop_team`](../settings.md#online-co-op) | choice | none | See the linked settings reference. |  |
| Player duels (experimental) | [`coop_duel`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |  |
| When you lose | [`coop_duel_end`](../settings.md#online-co-op) | choice | hearts | See the linked settings reference. |  |
| Player bumping (experimental) | [`coop_bump`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |  |
| Party HUD | [`coop_party_hud`](../settings.md#online-co-op) | on/off | 1 | See the linked settings reference. |  |
| Arrows to other players | [`coop_arrows`](../settings.md#online-co-op) | on/off | 1 | See the linked settings reference. |  |
| Ping display | [`coop_ping_hud`](../settings.md#online-co-op) | choice | always | See the linked settings reference. |  |
| **Share your outfit** | | | | | |
| Include the dyes | [`outfit_dyes`](../../totk.ini.example) | on/off | 1 | Outfits page (Game > Outfits): what the code and the picture card of a shared outfit carry beside its pieces, and the creator's name on them (empty: none). |  |
| Include skin, hair, eyes and nails | [`outfit_colors`](../../totk.ini.example) | on/off | 1 | Outfits page (Game > Outfits): what the code and the picture card of a shared outfit carry beside its pieces, and the creator's name on them (empty: none). |  |
| **Outfit cards** | | | | | |
| Achievements | [`achievements`](../../totk.ini.example) | on/off | 0 | Achievements (1 = on): 53 goals of the story, the shrines, exploration, combat and collecting, read from the running game on versions 1.2.1 and 1.4.3. |  |
| Chime | [`ach_sound`](../../totk.ini.example) | on/off | 1 | A short chime with each pop-up (0 = off). |  |
| Pause with cheats on | [`ach_pause_cheats`](../../totk.ini.example) | on/off | 1 | Nothing unlocks while a cheat is on (0 = cheats do not matter). |  |
| Amiibo rewards | [`ach_rewards`](../../totk.ini.example) | on/off | 0 | Amiibo items as rewards for 35 of them (1 = on): outfits, weapons and paraglider fabrics, each once per playthrough. |  |
| Report to RecompLauncher | [`ach_report`](../../totk.ini.example) | on/off | 0 | Tell RecompLauncher which achievements are unlocked (1 = on), when it started the game. |  |
| **Preset files** | | | | | |
| Include the weather | [`look_weather`](../../totk.ini.example) | on/off | 0 | Presets also save and set world_weather and world_blood_sky. |  |
| **Switch by itself** | | | | | |
| Switch presets by themselves | [`look_auto`](../../totk.ini.example) | on/off | 0 | Look presets (F1 > Graphics > Look presets): the picture settings (color, light, fog, depth of field, effects) as text files in the look-presets folder next to totk.exe. |  |
| **Day and night on the surface** | | | | | |
| Day starts | [`look_day_start`](../../totk.ini.example) | choice | 06:00 | the game's own time: when the day preset starts to fade in |  |
| Night starts | [`look_night_start`](../../totk.ini.example) | choice | 19:00 | when the night preset starts to fade in |  |
| Day and night fade | [`look_fade`](../../totk.ini.example) | slider | 30 | game minutes the change between day and night takes (0 to 180); about a second each |  |
| **Other places** | | | | | |
| Fade between places | [`look_area_fade`](../../totk.ini.example) | slider | 2 | seconds the change to another part of the world takes (0 to 10) |  |
| Window size | [`window_size`](../../totk.ini.example) | choice | 1920x1080 | Window client area in screen pixels (640x360 to 7680x4320), and fullscreen: 0 a window, 1 borderless over the screen (quick Alt+Tab), exclusive the game takes the screen for itself and gives it back on Alt+Tab; where the driver refuses that, the window stays borderless. | GPU cost: none by itself (present scale only; Output resolution sets 3D cost) — change to resize the window. |
| Monitors to fill | [`borderless_monitors`](../../totk.ini.example) | choice | one | the game runs take effect at once. | GPU cost: none by itself (the picture is scaled to the window); a game resolution of the wide shape costs what its pixels cost. |
| Monitors of different sizes | [`borderless_area`](../../totk.ini.example) | choice | shared | What that window covers when the monitors differ in size or are not level: shared, the default, only the height (or, one above the other, the width) that all of them show, so nothing is cut off and the rest of a larger monitor keeps the desktop; full all of them, where the picture beyond a smaller monitor's edge cannot be seen. | GPU cost: none by itself (the picture is scaled to the window); a game resolution of the wide shape costs what its pixels cost. |
| Game resolution | [`output_res`](../../totk.ini.example) | choice | 1920x1080 | Game resolution: the size the game draws its picture and interface in (1280x720 to 7680x4320). | GPU cost: very high (scales with pixel count; 1440p is 0.44x of 4K, 1080p 0.25x) — lower first when GPU-bound. |
| HUD width | [`hud_width`](../settings.md#hud_width) | choice | 16:9 keeps the HUD on the middle one of three. Exclusive fullscreen always has one monitor. Changes while | Monitors the borderless window (fullscreen = 1) covers, on Windows: one (the default), the monitor the game is on; all; or their numbers, such as 1,2. | GPU cost: none — constrains HUD width on ultrawide screens without changing 3D rendering. |
| Upscaler | [`scene_upscaler`](../../totk.ini.example) | choice | off | The temporal upscaler for the 3D scene: off (the game's own scaling and FXAA), dlss (NVIDIA DLSS, on NVIDIA RTX GPUs with the DLSS model from NVIDIA's DLSS SDK next to the executable: Windows nvngx_dlss.dll next to totk.exe; Linux libnvidia-ngx-dlss.so.<version> next to totk, with the NVIDIA driver's libnvidia-ngx.so.1 installed), fsr3 (AMD FSR 3.1 from AMD's FidelityFX SDK, on any GPU) or fsr4 (AMD FSR 4, Windows only, on the Radeon GPUs AMD's FSR SDK libraries offer it for, with amd_fidelityfx_loader_vk.dll and amd_fidelityfx_upscaler_vk.dll next to totk.exe, which the setup downloads; without FSR 4 for the GPU the log says so and the scene upscaler is off). | GPU cost: saves significant GPU time below native (~0.5-1.5 ms overhead) — enable DLSS or FSR 3.1/4 for higher FPS or crisp AA. |
| Render scale | [`render_scale`](../../totk.ini.example) | choice | game | 3D render scale: the scene's size relative to the game resolution, game (5/6, the game's own 1600x900 at 1080p) or a percentage (25 to 400); above 100 supersamples the scene (anti-aliasing). | GPU cost: very high (scales with pixels squared; 83% is 0.69x of 100%) — lower to gain FPS, raise above 100% for SSAA. |
| Shadow map size | [`shadow_res`](../../totk.ini.example) | choice | game | Sun shadow map size: game (the game's own, which changes with the view and drops to about 400 near the ground, so leaf shadows look blocky and jump) or a fixed 256, 512, 768, 1024, 1536 or 2048. | GPU cost: moderate (higher fixed map sizes cost more shadow fill and VRAM) — 1024-2048 fixes blocky close shadows on mid/high GPUs. |
| Shadow resolution | [`shadow_scale`](../../totk.ini.example) | choice | 1 | Shadow map resolution: the game's sun cascades are 960x960 (and its static shadow maps 1440 and 720) whatever the game resolution; 2 to 4 draws them that many times larger on each side, for sharper shadows. | GPU cost: moderate to high (2x is 4x shadow pixels, 4x is 16x) — 2x is the sweet spot; avoid 3x-4x on handhelds or 8 GB GPUs. |
| Shadow distance | [`shadow_range`](../../totk.ini.example) | choice | 100 | Sun shadow cascade range in percent of the game's (its cascades end at 20, 40, 80 and 160 m), 50 to 400: higher moves the steps where shadows turn softer further away, and spreads the shadow map over more ground. | GPU cost: low (same shadow map stretched further, slightly more caster draws) — raise to push cascade seams further out. |
| Grass range | [`grass_range`](../../totk.ini.example) | choice | 100 | How far around the camera grass grows, in percent of the game's (its near grass map covers 62.5 m), 50 to 400. | GPU cost: moderate to high (CPU+GPU foliage draw grows with distance) — keep 1x on handhelds, raise 1.5x-2x on fast PCs. |
| Draw distance | [`draw_distance`](../settings.md#graphics-experiments) | choice | off | Draw distance for static scenery (terrain props, trees, rocks, ruins, caves): scales the display and load radii (1.20x, 1.35x, 1.50x) and widens the LOD middle band (50 -> 60, 70, 80 m). | GPU and CPU cost: low to moderate (more scenery stays drawn; 32-64 MiB more actor heap) — lower first in dense areas. |
| Game language | [`lang`](../../totk.ini.example) | choice | en-US | Language: a Windows locale such as de-DE, or a Switch code (en-US, ja, zh-Hant, ...). |  |
| Graphics card | [`gpu_index`](../../totk.ini.example) | row | 0 | Which GPU to use: its index in the log, or part of its name. | GPU cost: depends on the chosen adapter — change only on multi-GPU systems to force the discrete GPU. |
| **Built-in fixes** (closed until opened) | | | | | |
| Game speed follows the clock | [`realtime`](../../totk.ini.example) | on/off | 1; the game goes to 240 at most, 480 with frame_gen: its physics crashes on shorter steps. Changes while the game runs take effect at once. | Frame rate limit: 30, 40, 45, 60, 72, 80, 90, 120, 144, 240, 360, any integer from 30 to 360, display (the refresh rate of the window's monitor, at most 360), or uncapped (as many as the game can take). |  |
| Flowing garments | [`garment_motion`](../settings.md#clothing) | on/off | 0 | Flowing garments (game 1.4.3). |  |
| Loose cloth | [`cloth_loose`](../settings.md#clothing) | slider | 0 | Loose cloth, 0 to 100 (percent): capes, hoods, scarves and skirts swing more from less movement, much like in the Switch 2 version. |  |
| High frame rate fixes | [`highfps_fix`](../../totk.ini.example) | on/off | 1 | Fix high-fps physics bounce. |  |
| Climbing speed fix | [`climb_fix`](../../totk.ini.example) | on/off | 1 | Climbing walls and ladders at full speed above 60 fps; 30 and 60 fps are unchanged. |  |

## ZGW patches

_This page's rows are actions or are built at run time, so there are no ini keys to list._

## Texture packs

| Row | ini key | Control | Default | What it does |
|---|---|---|---|---|
| **Memory** | | | | |
| Extra texture heap | [`tex_heap_extra_mb`](../../totk.ini.example) | slider | 0 | Extra room in MiB (0 to 16384) for the heap the world's textures stream into, for HD texture packs. |
| Compress ASTC to BC3 | [`astc_bc`](../../totk.ini.example) | choice | 1 | With astc = gpu: re-encode the decoded ASTC textures to BC3, a quarter of the video memory, textures slightly blockier, 0 or 1. |

---

Regenerate with `python tools/menu_map.py --write docs/settings-menu.md`; `--check` fails when a page is stale.
