# Architecture

CLudo is one program built from small modules. A module only uses modules
below it.

| Layer | Files | Job |
|---|---|---|
| Program | `main`, `lobby`, `play`, `setup`, `pages`, `rules_ui`, `app` | menus, rooms, the game screen, dialogs |
| Game control | `match` | one running game: local, hosted or joined |
| Network | `lan_host`, `lan_client`, `lan_scan`, `proto`, `net` | rooms, messages, finding games, sockets |
| Rules | `engine`, `ai`, `rng` | Ludo itself, computer players, dice |
| Drawing | `board`, `widgets`, `form`, `theme`, `screen` | board, boxes, dice, colours, cell grid |
| System | `term_win`, `term_posix`, `keys`, `store`, `plat`, `text` | keyboard, mouse, files, clock, UTF-8 |

## The rules engine is a pure state machine

`engine.c` never prints, never waits and never rolls a die. It is given a die
value or a token choice, changes a `LudoGame`, and reports what happened in a
`LudoEvent`. The same inputs always give the same state on every machine. That
makes it easy to test, to save, and to play over a network.

## A match hides where the players sit

`match.c` turns three situations into one stream of events:

- **Local:** the match rolls the dice, asks bots for their moves and applies
  what the people at the keyboard do.
- **Host:** the same, and every result is also sent to the guests. Requests
  from guests are only carried out when the engine allows them.
- **Guest:** the match sends requests, and replays the results on its own copy
  of the engine. Each result carries a hash of the state. If the hashes ever
  differ, the guest asks for the full state.

## The screen plays events back

The newest state can be ahead of what is on the screen. `play.c` keeps its own
copy, takes one event at a time and animates it: the die tumbles, the token
walks, captured tokens run home. Input is accepted once the screen has caught
up.

There are no threads. Every loop draws a frame, waits up to 33 ms for a key and
polls the network. Dialogs draw the scene behind them on every frame, so a
Wi-Fi game continues while a dialog is open.

## Drawing

Everything is drawn into a grid of cells in memory. `scr_present()` compares it
with the previous frame and sends only the differences, which avoids flicker
and keeps the game smooth over a slow connection. Colours are always 24-bit
inside the program and are reduced for terminals with fewer colours. ASCII mode
replaces glyphs at the same place.

## Files

Settings, statistics and saved games are text files in
`%APPDATA%\cludo` on Windows and `~/.local/share/cludo` elsewhere, or in
`$CLUDO_HOME`. They are written to a temporary file first and then moved into
place, so a crash cannot leave half a file. Saves carry a checksum and are
validated before use.

All text and paths inside the program are UTF-8. Only `plat.c` and the
`term_*` files convert to what the system wants. `widths.h` knows how many
columns each Unicode character takes.
