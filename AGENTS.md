# Omaread

## Rules

- **No comments in the codebase.** Do not add comments (`//`, `/* ... */`, `<!-- ... -->`, or `#` comments other than script shebangs) in `src/`, `tests/`, `CMakeLists.txt`, `bin/`, or `.github/`. Vendored third-party files under `src/web/foliate-js/` are excluded. Enforced automatically by `noCommentsInCodebase` in `./bin/test`.
