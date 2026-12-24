# CLudo

Ludo for your terminal: a full-colour, animated board, played on one keyboard,
against bots, or with friends on the same Wi-Fi. Written in pure C with no
libraries.

![A game in progress](docs/screenshots/game.png)

## Features

- **One device:** 2 to 4 players take turns at the same keyboard, with bots in
  any free seat.
- **Same Wi-Fi:** one player hosts, the others find the game in a list and
  join. Lobby, chat, turn limit, and a bot that fills in when someone loses the
  connection until they are back.
- **Bots** in three strengths, and a hint key when you are stuck.
- **The complete rules,** with house rules you can switch one by one: safe
  stars, blocks, extra rolls, three sixes, 2 v 2 teams and more.
- **It looks good:** 24-bit colour, shaded tokens, tumbling dice, walking
  tokens, several themes including a colour-blind-safe one, and three board
  sizes that adapt to the window. Falls back to 256 or 16 colours or plain
  ASCII.
- **Keyboard and mouse.**
- **Save and load,** automatic saving, and statistics.
- **Windows, Linux and macOS** from the same source.

| | |
|---|---|
| ![Main menu](docs/screenshots/menu.png) | ![Wi-Fi lobby](docs/screenshots/lobby.png) |
| ![Choosing players and rules](docs/screenshots/setup.png) | ![Results](docs/screenshots/results.png) |

## Build and play

You need a C compiler, nothing else.

**Windows**

```bat
git clone https://github.com/AmmaarBakshi/CLudo.git
cd CLudo
.\build.bat
.\cludo
```

If you have no compiler: `winget install BrechtSanders.WinLibs.POSIX.UCRT`,
then open a new terminal. Use Windows Terminal, PowerShell or cmd rather than
Git Bash.

**Linux and macOS**

```sh
git clone https://github.com/AmmaarBakshi/CLudo.git
cd CLudo
make
./cludo
```

`sudo make install` copies it to `/usr/local/bin`.

The window needs at least 80 x 24 characters. From 94 x 30 on you get the
medium board, from 124 x 45 on the large one.

## Playing over Wi-Fi

1. Connect all devices to the same network and start CLudo on each.
2. One player chooses **Host a Wi-Fi game**, sets up the seats and opens the
   room.
3. The others choose **Join a Wi-Fi game** and pick the room from the list.
4. Everybody presses **R** when ready, and the host presses **S** to start.

If the room is not in the list:

- **Allow CLudo in the host's firewall.** Windows asks the first time. Many
  home networks are set to "Public" in Windows, so allow public networks as
  well. If you dismissed the question, Windows blocks the game without telling
  you: search for "Allow an app through Windows Firewall" and tick `cludo.exe`.
- Type the address from the host's screen instead of using the list.
- Guest and school networks often keep devices from reaching each other. A
  phone hotspot usually works.

The connection is not encrypted and the host rolls the dice, so play with
people and on networks you trust. Details are in
[docs/PROTOCOL.md](docs/PROTOCOL.md).

## Keys

| Key | |
|---|---|
| Space, Enter | roll the dice, or move the marked token |
| 1 2 3 4 | move that token at once |
| Arrows, Tab | mark another token |
| H | hint |
| F / C | animation speed / colour theme |
| T | chat (Wi-Fi games) |
| Esc | menu, saving, leaving |

With the mouse, click the dice to roll and a token to move it.

## Rules

Bring your four tokens out of the yard, once around the board and home. A 6
releases a token and gives another roll. Landing on an opponent sends that
token back. The exact number is needed to reach the centre.

| House rule | Classic | Quick | Master |
|---|---|---|---|
| Star squares are safe | yes | yes | yes |
| Two tokens of one colour block the way | yes | yes | yes |
| Another roll for a capture | yes | yes | yes |
| Another roll for a token home | yes | yes | yes |
| A third 6 in a row ends the turn | yes | yes | yes |
| A 1 also releases a token | no | yes | no |
| Capture once before your home column opens | no | no | yes |
| Tokens needed to win | 4 | 2 | 4 |
| Tokens on the board at the start | 0 | 1 | 0 |

Every rule, and 2 v 2 teams, can be set separately before a game.

Some details:

- A block stops opponents on every square, with one exception: a token may
  always come out onto its own start square.
- When a colour must capture before going home, its tokens go around again
  until it does, and it cannot form blocks before that.
- When fewer than four tokens are needed, the remaining tokens of a finished
  colour stay on the board. They can be captured but form no blocks.
- In a team game, partners never capture or block each other. Whoever is done
  rolls for the partner, and the team wins when both are done.

## Command line

```
cludo --host                 open a room right away
cludo --join 192.168.1.20    join a room by address
cludo --name Ava             set your name
cludo --theme NAME           choose a theme; --themes lists them
cludo --color 256            mono, 16, 256 or true
cludo --ascii                plain ASCII characters
cludo --help                 everything else
```

Options apply to that one start. To keep a name, theme or ASCII mode, choose
it under Settings.

## Contributing

Ideas, bug reports and pull requests are welcome: see
[CONTRIBUTING.md](CONTRIBUTING.md). [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)
explains how the code is organised.

## License

[MIT](LICENSE)
