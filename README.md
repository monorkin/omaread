# Omaread

Fast, keyboard-first e-book reader for Omarchy.

Reads **EPUB**, **MOBI**, **AZW3 / KF8**, **FB2**, and **CBZ** books in a single native Qt 6 / Qt Quick binary that follows the Omarchy theme (light and dark), Hyprland window rounding, and system language live.

## Stack

- **C++20 + Qt 6 Quick (QML) + CMake**
- **Qt WebEngine** (lazy-loaded on first book open so empty launches are instant) + bundled **[foliate-js](https://github.com/johnfactotum/foliate-js)** (MIT)
- Custom `omaread://` `QWebEngineUrlSchemeHandler` streaming books straight from disk with no temp extraction or local HTTP server
- Atomic state persistence (`QSaveFile`) for per-book reading positions, bookmarks, and typography settings

## Shortcuts

| Key | Action |
| --- | --- |
| `Ctrl+O` | Open a book |
| `Space` / `→` / `L` / `J` / `PgDn` | Next page |
| `Shift+Space` / `←` / `H` / `K` / `PgUp` | Previous page |
| `T` | Show or hide contents sidebar |
| `/` / `Ctrl+F` | Search in book |
| `B` | Toggle bookmark on current page |
| `A` | Reading appearance (font size, family, line spacing, margins, layout, page transition) |
| `+` / `-` / `0` | Increase, decrease, or reset font size |
| `F` | Cycle font family (Serif / Sans / Mono / Dyslexic) |
| `M` | Toggle paginated or scrolled view |
| `C` | Switch between one or two pages |
| `[` / `]` | Jump back or forward in link history |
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

MIT. Bundles [foliate-js](https://github.com/johnfactotum/foliate-js) (MIT) and adapts Omarchy's app template & `PortalFilePicker` (MIT).
