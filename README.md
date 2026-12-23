# Omaread

Fast, keyboard-first e-book reader for Omarchy.

Reads **EPUB**, **MOBI**, **AZW3 / KF8**, **FB2**, and **CBZ** books in a single native Qt 6 binary that follows the Omarchy theme (light and dark), Hyprland window rounding, and system language live.

## Stack

- **C++20 + Qt 6 Widgets + CMake** (no Chromium, no QML runtime, single process)
- Native C++ book parsers (**libzip** BSD + **pugixml** MIT + native PalmDOC/HUFF-CDIC/KF8 decoder)
- **[litehtml](https://github.com/litehtml/litehtml)** (BSD-3-Clause) HTML5/CSS3 layout engine painted natively with `QPainter` — single process, no Chromium/WebEngine overhead
- **XDG config + SQLite storage**: global typography settings in `~/.config/omaread/config.json` (atomic `QSaveFile`), and per-book positions, bookmarks, highlights, and notes in `~/.local/share/omaread/books.db` (SQLite WAL mode, keyed by file content hash)

## Shortcuts

| Key | Action |
| --- | --- |
| `Ctrl+O` | Open a book |
| `Space` / `→` / `PgDn` / `J` / `L` | Next page |
| `Shift+Space` / `←` / `PgUp` / `K` / `H` | Previous page |
| `[` / `]` | Jump back or forward in link history |
| `T` | Show or hide contents sidebar |
| `B` | Toggle bookmark on current page |
| `N` | Show or hide highlights and notes |
| `/` / `Ctrl+F` | Search in book |
| `Ctrl+Enter` | Save highlight note |
| `A` | Reading appearance (font size, family, line spacing, margins, layout, page transition) |
| `+` / `-` / `0` (or `Ctrl+`) | Increase, decrease, or reset font size |
| `F` | Cycle font family (Serif / Sans / Mono / Dyslexic) |
| `M` | Toggle paginated or scrolled view |
| `C` | Switch between one or two pages |
| `Esc` | Close panel or overlay |
| `?` | Show or hide shortcuts |
| `Q` / `Ctrl+Q` | Quit |

## Build & Test

```bash
./bin/lint
./bin/build
./bin/test
cmake --install build --prefix ~/.local
```

## License

MIT. Uses [litehtml](https://github.com/litehtml/litehtml) (BSD-3-Clause), [libzip](https://libzip.org/) (BSD), [pugixml](https://pugixml.org/) (MIT), [woff2](https://github.com/google/woff2) (MIT), [SQLite](https://www.sqlite.org/) (Public Domain), [OpenDyslexic](https://opendyslexic.org/) (SIL OFL 1.1), and adapts Omarchy's app template & `PortalFilePicker` (MIT).
