# AGENTS.md

This file provides guidance to coding agents (Claude Code, Codex, etc.) when working with code in this repository.

## Overview

DPTLib is a platform-independent C99 library (base, databases, datastruct, framebuf, geom, io, text, utils modules) shared across the author's projects (PrivateEye, MotionMasks, Wuss, etc). The `wuss` window manager and its demo moved to their own repository (`../Wuss`), which fetches DPTLib with `FetchContent`; keep DPTLib free of wuss code. Targets desktop (Linux/macOS/Windows) and RISC OS (via GCCSDK).

## Build

Build directories are per-config and already created; there is **no** plain
`build/` — never invoke `./build/DPTLibTest` or `cmake --build build`.

- `build-asan/`  — **default**. Debug, core tests (`BUILD_TESTS=YES`), ASan +
  UBSan on (`USE_ASAN=YES`). Use this unless told otherwise.
- `build-sdl/`   — Release, ASan on, SDL tests on (`BUILD_SDL_TESTS=ON`).
- `build-nosdl/` — Release, core tests only.
- `build-coverage/` — Debug, core tests, Clang source-based coverage
  (`USE_COVERAGE=YES`). Run `tools/coverage.sh [tests...]` from the repo root:
  it configures if needed, builds, runs the tests, prints a per-file summary
  and writes `build-coverage/coverage/index.html`.
- `build.xc/`    — Xcode generator, MinSizeRel.
- RISC OS: GCCSDK cross build via an external toolchain file; no build dir is
  kept. Leave alone unless working on RISC OS.

CMake options: `BUILD_TESTS`, `BUILD_SDL_TESTS`, `USE_ASAN` (ASan + UBSan),
`USE_COVERAGE`, `USE_FORTIFY` (bundled Fortify), `DPTLIB_IMAGES_READ_ONLY`
(libpng no write), `DPTLIB_CRT` (`DPTLibCRT`, a CRT post-effect needing SDL3;
`CRTTest` with `BUILD_TESTS`, run by hand). `BUILD_TESTS` only builds `DPTLibTest` when DPTLib is the
top-level project, not when a parent project (Wuss) fetches it.

(Re)configure a dir only if its `CMakeCache.txt` is missing or you are changing
options:
```
cmake -B build-asan -G Ninja -DBUILD_TESTS=YES
```

Build:
```
cmake --build build-asan --target DPTLibTest
```

Requires libpng and libjpeg (`find_package(PNG)`, `find_package(JPEG)` on non-RISC OS). On RISC OS the build fetches and patches zlib/libpng and builds libjpeg-turbo itself via `FetchContent` (see `cmake/*.patch`).

## Testing

Run from the **repo root** so `-resources .` resolves the fixture files:
```
./build-asan/DPTLibTest-debug -resources .
```

Run a subset by naming tests (names come from the `tests[]` table in `apps/test/main.c`, e.g. `atom`, `bitvec`, `curve`, `pickle`, `stream`, `packer`):
```
./build-asan/DPTLibTest-debug -resources . atom bitvec
```

The binary name carries a per-config suffix: `DPTLibTest-debug` in Debug dirs
(`build-asan/`), plain `DPTLibTest` in Release dirs (`build-sdl/`,
`build-nosdl/`). The CMake target is `DPTLibTest` either way.

SDL / interactive tests use the `build-sdl` binary instead. Pass `-autoquit`
to have each interactive window quit by itself after 60 frames instead of
waiting for Q.

Success prints `++ Tests completed in Ns: N of N tests passed.`

`DPTLibBench` (built with the tests) times the span blends, `composite` and
`bitmap_resize` and prints a checksum of each output. Run
`./build-nosdl/DPTLibBench` before and after a change to a pixel loop: the
timings must improve and the checksums must not change.

### Adding a new test

1. Write `libraries/<area>/<module>/test/<module>-test.c` exposing a `result_t <module>_test(const char *resources)`.
2. Declare it as `extern testfn_t <module>_test;` in `include/test/all-tests.h` (grouped by area).
3. Add `{ "<module>", <module>_test }` to the `tests[]` table in `apps/test/main.c`.
4. Add the new `.c`/`.h` files to `TEST_SOURCES` in `CMakeLists.txt`.

## Architecture

**Module layout.** Each module is split between `include/<area>/<module>.h` (public API, `extern "C"`, Doxygen-documented) and `libraries/<area>/<module>/` (implementation `.c` files, often one function per file, plus a private `impl.h` for the opaque struct and internal-only declarations).

New source/header files must be added by hand to the relevant `set(..._SOURCES ...)` list and, for public headers, to `PUBLIC_HEADERS`, in `CMakeLists.txt` — there is no globbing.

**Internal naming.** (Examples are from Wuss, which follows the same rules.) Functions declared in a private `impl.h` and not part of the public header use a double-underscore prefix, e.g. `wuss__titlebar_height_for`; internal-only enum constants still use the module's normal single-underscore style (e.g. `wuss_WINDOW_STATE_TOGGLED`), matching public enums. Per-instance internal state that isn't part of the public appearance API (e.g. `struct wuss_window`'s toggled/maximised state) is kept as a bitflags enum with `wuss__window_*` accessor helpers rather than loose `int`/`bool` fields, leaving room to add flags without growing the struct.

**Error handling.** No exceptions; functions return `result_t` (`include/base/result.h`). Each module reserves a `result_BASE_<MODULE>` offset block and defines its own `result_<MODULE>_*` codes starting from that base. Common generic codes (`result_OK`, `result_OOM`, `result_BAD_ARG`, etc.) live at `result_BASE_GENERIC`. Callers typically check `rc != result_OK` and propagate.

**Debug/logging.** `include/base/debug.h` provides `logf_info/warning/error/fatal/abort`, plus `check(err)` (log-and-`goto failure`) and `sentinel` (unreachable-code marker), both of which are compiled out entirely when `NDEBUG` is set — don't rely on their side effects in release builds.

**Test structure.** There is a single test binary (`DPTLibTest`, from `apps/test/main.c`) that dispatches to per-module `<module>_test(resources)` functions declared centrally in `include/test/all-tests.h`. Tests return `result_TEST_PASSED`/`result_TEST_FAILED` (`result_BASE_TEST`).

**Notable sub-libraries with their own docs** (`docs/<area>/*.md`): `io/stream` (chainable byte-stream sources/transforms, PackBits and move-to-front compression), `framebuf/bmfont` (proportional bitmap fonts loaded from specially-formatted PNGs), `framebuf/bordertiles` (tiles for the border between two textures), `framebuf/colourspace` (sRGB to and from CMYK, HSL, HSV and OKLab), `framebuf/composite` (Porter-Duff compositing on RGBA/BGRA bitmaps), `framebuf/pixelmap` (cached deep-to-paletted colour conversion tables for blit inner loops), `framebuf/dither` (error-diffusion dithering to a palette), `framebuf/kmeans` (k-means colour quantiser seeded from Wu's), `framebuf/octree` (octree colour quantiser for optimised palettes), `framebuf/particles` (looping particle animations), `framebuf/quadtile` (a tile cut from a photograph, with its perspective corrected), `framebuf/synth` (tiling texture synthesis from a sample, in steps), `framebuf/wu` (Wu's colour quantiser for optimised palettes), `framebuf/drawing`, `framebuf/rle-bitmap`, `datastruct/cache`, `databases/pickle`, `databases/tag-db`, `geom/packer`.

**RISC OS.** `TARGET_RISCOS` (set by an external toolchain file) switches CMake to fetch/build zlib+libpng+libjpeg-turbo from source, link OSLib from `$GCCSDK_INSTALL_ENV`, and applies `riscos_set_flags()`. `pngusr-ro.dfa`/`pngusr-rw.dfa` select libpng's build config depending on `DPTLIB_IMAGES_READ_ONLY`.

## Code style

- C99, `-Wall -Wextra -pedantic`. Allman brace style, 2-space indentation, tabs converted to spaces (see `.astylerc`/`.editorconfig` — astyle is the formatter of record, but the user runs it; never run astyle yourself — hand-format edits).
- Declare variables at the top of each scope (pre-C99 style is followed throughout, even though the standard is C99), ordered by first use. Exception: a `result_t` status local (`rc`, `err`, `crc`, ...) is always declared first in its block, ahead of the use-ordered locals.
- File header comment format: `/* filename.c -- one-line description */`.
- Section breaks within files use `/* ----- ... ----- */` rule comments.
- Public API docs use Doxygen (`\file`, `\param`, `\return`); a `Doxyfile` exists for generating them.
- Edit `.c`/`.h` files with the Edit tool, never `sed -i` line-range splices — they corrupt the Allman/2-space layout and can't be verified without re-reading. To inspect exact bytes or indentation, Read the file; don't shell out to `cat -A`/`cat -v`.
- After editing any `.c`/`.h` function prototype or definition, run `python3 tools/fmt/wrap_protos.py <file>`; after editing a header's Doxygen, run `python3 tools/fmt/wrap_doxygen.py <file>` (skip vendored headers).
- Before committing any `.c`/`.h` changes, run `python3 tools/fmt/realign_decls.py <file>` (declaration-block alignment) and `python3 tools/fmt/balance_braces.py <file>` (if one branch of an `if`/`else` chain is braced, brace them all) alongside `wrap_protos.py`/`wrap_doxygen.py` on the same files.

## Reuse library intrinsics

Before hand-rolling, grep `include/` for an existing helper. Do not re-implement these:

- Growable arrays: `array_grow` / `array_shrink` / `array_delete_element(s)` (`utils/array.h`), never a bare `realloc` doubling block. Also `datastruct/vector.h`, `list.h`, `hash.h`, `bitvec.h` before writing new containers.
- `MIN` / `MAX` / `CLAMP` / `SWAP` / `NELEMS` / `NOT_USED` / `DIVIDE_ROUNDING_UP` (`base/utils.h`).
- Sorted lookup: `utils/bsearch.h`. Maths and fixed point: `utils/maths.h`, `utils/fxp.h`.
- Rectangles: `box_t` helpers in `geom/box.h` (`box_intersection`, `box_is_empty`, `box_list_add`, `BOX_INIT`...), `geom/line.h` for line clipping.
- Pixel sets and polygons: `geom/region.h` (sparse per-row runs; box and even-odd polygon fill, contains, outline). Do not use dense per-pixel masks or write scanline fills.
- Bitmap compression: `bitmap_compress` / `bitmap_decompress` (`framebuf/bitmap.h`); drawing primitives in `framebuf/screen.h`.
- File paths: build them with `pathf` (`io/path.h`) from `/`-separated pieces, never a raw `snprintf("%s/%s")`; RISC OS needs `.` separators and no extension. `pathf` returns one shared static buffer, so copy the result before the next call. Use `path_leaf`, `path_leaf_valid`, `path_leaf_strip_ext` and `path_is_full` rather than `strrchr(path, '/')`. When joining a directory and a leaf that may contain `.` (a listing's entries), `pathf` would mangle it: use `path_join` instead.
- Errors: `result_t` codes and `check` / `sentinel` (`base/result.h`, `base/debug.h`).

If a new helper is generic (no dependence on the calling module), put it in the matching library area with a test, not in a demo or task.

## Commit messages

Use [Conventional Commits](https://www.conventionalcommits.org/): `<type>[optional scope]: <description>`, e.g. `fix(pickle): handle zero-length blobs`. Common types: `feat`, `fix`, `docs`, `refactor`, `test`, `chore`, `ci`, `build`. Add a `!` before the colon (or a `BREAKING CHANGE:` footer) for breaking changes.

When the user says "commit": stage the relevant files and `git commit` with the
message passed via repeated `-m` flags (subject, then body). Do **not** write a
`COMMIT_MSG` / `COMMIT_MSG_TMP` file. Never `git push` unless explicitly asked —
pushing prompts for an SSH key passphrase and will hang.

## Releases

`tools/release.py` runs the release, one step per command, from the repo root. Wuss uses the same script (`../DPTLib/tools/release.py`).

1. `release.py check`: read-only preflight. Needs a clean `develop` level with `origin`, a non-empty `[Unreleased]` CHANGELOG section, matching versions in README and CMake and an unused tag.
2. `release.py cut --test`: runs the tests, dates the CHANGELOG section and commits `chore(release): cut X.Y.Z`.
3. `release.py merge`: fast-forwards `main` to `develop`, makes the signed tag and returns to `develop`.
4. `release.py push`: pushes `develop`, `main` and the tag. Only when the user asks.
5. `release.py start [X.Y.Z]`: sets the next version (default: next minor) and commits `chore: start X.Y.Z`.

The version comes from `CMakeLists.txt`; `start` sets it, so a cut never changes it. Add `-n` to print the steps without running them, and `--trailer "Co-Authored-By: ..."` to append the attribution trailer.
