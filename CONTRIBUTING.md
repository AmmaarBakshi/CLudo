# Contributing to CLudo

Bug reports, ideas and pull requests are welcome.

## Ground rules

- **Pure C11, no libraries.** Only the C standard library and what the
  operating system provides (console, sockets, clock). No code generators, no
  vendored dependencies.
- It must build without warnings on Windows (MinGW-w64), Linux and macOS.
- The rules engine stays free of I/O and randomness, so that every player in a
  Wi-Fi game computes the same result.
- Everything that arrives from the network or from a file is untrusted. Check
  lengths and ranges, run `ludo_valid()` on game states and `text_clean()` on
  text.

## Building and testing

```sh
make               # Windows: mingw32-make, or build.bat
make -j4 test      # every test program
make debug         # with AddressSanitizer and UBSan (Linux, macOS)
```

`build/test_e2e 5` runs a single end-to-end test, here number 5.

Each `tests/test_*.c` file is a program of its own and is picked up
automatically. A change in behaviour needs a test. For a change to the
screens, please attach a screenshot to the pull request.

[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) explains how the parts fit
together, and [docs/PROTOCOL.md](docs/PROTOCOL.md) describes the network
messages.

## Style

- Four spaces, lines up to 80 columns, `snake_case`, `static` for everything
  that is not in a header.
- Comments explain why, not what.
- Small commits with a short message in the imperative: "Add ...", "Fix ...".

## Adding a theme

Copy an entry in `src/theme.c`, change the colours and look at it with the
preview tool in `tools/preview.c`. The four seat colours must be easy to tell
apart, and text must stay readable on `panel`, `sel_bg` and `bg`.
