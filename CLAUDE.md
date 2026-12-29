# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

Mint Ink Toolbar is a C++20 / GTK3 / Cairo screen-annotation overlay with per-slide ink and a presentation timer. It targets Linux (X11 only; Wayland exits with a dialog) and Windows 10/11 (Win32, built with MSYS2 UCRT64). Documentation and most code comments are in Spanish; commit messages are English Conventional Commits.

## Commands

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/mint-ink-toolbar

ctest --test-dir build --output-on-failure                            # all unit tests
ctest --test-dir build -R '^PresentationSessionTest\.'                # one suite
./build/mint_ink_core_tests --gtest_filter='PathSanitizerTest.*'      # same, via gtest

./tests/integration/test_headless_x11.sh ./build/mint-ink-toolbar     # Xvfb + picom + D-Bus
packaging/linux/build-deb.sh                                          # .deb via CPack
packaging/windows/build-installer.sh                                  # NSIS + ZIP, in MSYS2 UCRT64
```

Dependencies are listed in `README.md`. On Windows the build directory is `build-win`.

- There is no linter or formatter; the check is a warning-free build (`-Wall -Wextra -Wpedantic`) and `git diff --check`.
- The app is single-instance: while another copy is running (including an installed `.deb`), launching the freshly built binary just raises the old one and exits.
- CI (`.github/workflows/ci.yml`) runs on pushes to `release/**`, `fix/**`, `feature/**` and on pull requests. A push to a `feat/**` branch alone does not trigger it. The Windows job is the only automated check of the Win32 code.

## Architecture

**Targets.** `mint_ink_core` (static lib, `src/core/`, no GTK or OS APIs) is all that the unit tests link, so logic that needs tests belongs there. All tests are in `tests/unit/test_core.cpp`. The executable adds UI, rendering, export and platform code. Sources are listed explicitly in `CMakeLists.txt`, separately per platform: DeckCraft, ONLYOFFICE, `ink_layer_files` and D-Bus are Linux-only; PowerPoint COM and Win32 IPC are Windows-only. Shared files (notably `src/main.cpp`) need `_WIN32` guards around either side.

**Wiring.** `src/main.cpp` is the application: state and behavior are lambdas inside `main()` that connect toolbar callbacks, IPC handlers, `CanvasState`, `PresentationSession` and the platform layer. `src/platform/x11/` and `src/platform/win32/` provide parallel implementations of session/overlay, input, monitors, hotkeys and `DocumentDetector`.

**Slide tracking.** A 250 ms poll detects the visible document and asks the host for its selected slide. `PresentationSession` keeps strokes per page and, when the host gives an ordered list of slide IDs, `SlideIdentityReconciler` remaps them on insert, delete and reorder. Identity rules live only in core; adapters just return neutral values. Each host delivers the selection differently:

| Host | Path |
|---|---|
| PowerPoint (Windows) | COM, in `win32_powerpoint_exporter.cpp` |
| DeckCraft (Linux) | `deckcraft-cli app --port 7979` (the port must be explicit) |
| ONLYOFFICE (Linux) | JS plugin in `integrations/onlyoffice-plugin/` posting to an HTTP bridge on `127.0.0.1:17643`; visual matching against thumbnails is a fallback |
| Impress | recognized for generic shortcuts only |

On Windows the poll runs on a detached thread because COM calls block while PowerPoint projects; `host_sync_generation` discards results that predate a stroke or a save. Long work goes through `run_without_blocking_ui`, which must not touch GTK or X11 from the worker.

**Saving ink.** Two different routes:

- Into the open editor (PowerPoint via COM; DeckCraft and ONLYOFFICE by inserting PNG layers planned by `plan_ink_layers`). The canvas is cleared only after the layers are confirmed saved, and a failed insert is rolled back.
- Directly into a closed PPTX/PPTM: `src/export/presentation_exporter.cpp` renders PNGs and runs a Python script embedded in that file as a raw string (needs `python3`/`python` at runtime), writing to a temp file with rollback.

PDF saving is deliberately blocked (`can_save_annotations`) until a later release; see `docs/decisions-and-backlog.md`.

The ONLYOFFICE plugin and the C++ bridge share a protocol, so change them together. ONLYOFFICE must be restarted after updating the plugin.

## Rules

- A window title or class is not proof that a document is ready; adapters must confirm document and selection before strokes are associated with it.
- Never clear annotations before the host's own save-confirmation criterion is met.
- Do not change working PowerPoint behavior while fixing another editor.
- Unit tests and CI do not exercise real editors. Changes to host integrations need the manual cases in `docs/testing.md`.
- `MINT_INK_ASSET_DIR` overrides where toolbar icons are loaded from.

## Documentation

`docs/` holds architecture, integrations, persistence, testing and ADRs. Status claims there are tied to the commit and editor versions they name; check `git log` before relying on them. The `especificaci_n_*.md` file at the root is the original spec and does not reflect the current scope (for example, it predates the Windows port).
