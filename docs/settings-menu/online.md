# Online tab

**F1** opens the menu. A row marked ↳ belongs to the setting above it and shows only while that one is on.

[← previous tab](game.md) · [All tabs](../settings-menu.md) · [next tab →](controls.md)

## Room

| Row | ini key | Control | Default | What it does |
|---|---|---|---|---|
| Co-op mode | [`coop_mode`](../settings.md#online-co-op) | choice | off | See the linked settings reference. |
| Room broker | [`coop_broker`](../settings.md#online-co-op) | row |  | See the linked settings reference. |
| Room code | [`coop_room_code`](../settings.md#online-co-op) | row |  | See the linked settings reference. |
| Server address | [`coop_host`](../settings.md#online-co-op) | row | 127.0.0.1 | See the linked settings reference. |
| Port | [`coop_port`](../settings.md#online-co-op) | row | 5578 | See the linked settings reference. |
| Player limit | [`coop_player_limit`](../settings.md#online-co-op) | slider | 4 | See the linked settings reference. |
| Enemy health per extra player | [`coop_enemy_health`](../settings.md#online-co-op) | slider | 0 | See the linked settings reference. |
| Enemy damage per extra player | [`coop_enemy_damage`](../settings.md#online-co-op) | slider | 0 | See the linked settings reference. |
| Far loaded areas | [`coop_far_areas`](../settings.md#online-co-op) | slider | 3 | See the linked settings reference. |
| Room password | [`coop_password`](../settings.md#online-co-op) | row |  | See the linked settings reference. |
| Local-only host (127.0.0.1) | [`coop_local_only`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |

## Players

_This page's rows are actions or are built at run time, so there are no ini keys to list._

## You

| Row | ini key | Control | Default | What it does |
|---|---|---|---|---|
| Player name | [`coop_name`](../settings.md#online-co-op) | row | Player | See the linked settings reference. |
| Character | [`coop_character`](../settings.md#online-co-op) | choice | link | See the linked settings reference. |
| Name color | [`coop_name_color`](../settings.md#online-co-op) | row | auto | See the linked settings reference. |

## Voice chat

| Row | ini key | Control | Default | What it does |
|---|---|---|---|---|
| Voice chat | [`coop_voice`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |
| **Your microphone** | | | | |
| Microphone | [`coop_mic`](../settings.md#online-co-op) | row |  | See the linked settings reference. |
| Voice activation | [`coop_activation`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |
| Voice threshold | [`coop_threshold`](../settings.md#online-co-op) | slider | 3 | See the linked settings reference. |
| Background noise gate | [`coop_gate`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |
| Microphone gain | [`coop_mic_gain`](../settings.md#online-co-op) | slider | 100 | See the linked settings reference. |
| Auto gain | [`coop_agc`](../settings.md#online-co-op) | on/off | 1 | See the linked settings reference. |
| Compressor | [`coop_compressor`](../settings.md#online-co-op) | on/off | 1 | See the linked settings reference. |
| **Hearing the others** | | | | |
| Voice output | [`coop_output`](../settings.md#online-co-op) | row |  | See the linked settings reference. |
| Proximity voice | [`coop_proximity`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |

## Playing together

| Row | ini key | Control | Default | What it does |
|---|---|---|---|---|
| **Shared by everyone** | | | | |
| Shared progress (experimental) | [`coop_progress`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |
| Teammate rescue (experimental) | [`coop_rescue`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |
| **Between players** | | | | |
| Team | [`coop_team`](../settings.md#online-co-op) | choice | none | See the linked settings reference. |
| Player duels (experimental) | [`coop_duel`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |
| Player bumping (experimental) | [`coop_bump`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |
| **On screen** | | | | |
| Party HUD | [`coop_party_hud`](../settings.md#online-co-op) | on/off | 1 | See the linked settings reference. |
| Arrows to other players | [`coop_arrows`](../settings.md#online-co-op) | on/off | 1 | See the linked settings reference. |

## Trading

| Row | ini key | Control | Default | What it does |
|---|---|---|---|---|
| Material trading (experimental) | [`coop_trading`](../settings.md#online-co-op) | on/off | 0 | See the linked settings reference. |

## Connection

| Row | ini key | Control | Default | What it does |
|---|---|---|---|---|
| Ping display | [`coop_ping_hud`](../settings.md#online-co-op) | choice | always | See the linked settings reference. |

---

Regenerate with `python tools/menu_map.py --write docs/settings-menu.md`; `--check` fails when a page is stale.
