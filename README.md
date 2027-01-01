# tree_directory_viewer

A minimalist POSIX C tree directory viewer recreating the hand-crafted C implementation from Hayyoth's video, [No AI. Build your own tree directory viewer in C by hand](https://www.youtube.com/watch?v=tiMHtc6l7xM).

By default, `tree_directory_viewer` matches the video's core `opendir()` / `readdir()` / `d_type == DT_DIR` design—2-space indentation per depth level, ANSI blue directory names, and skipping only `.` and `..`—while hardening the implementation for strict C11/POSIX safety:

- **No VLAs**: Dynamically allocates joined paths with integer-overflow checks and clean `malloc()` error handling.
- **Portable directory detection**: Uses the `d_type == DT_DIR` fast path with an `lstat()` fallback for `DT_UNKNOWN` (and platforms without `d_type`), without following symlinks to avoid cycles.
- **Trailing-slash normalization**: Cleanly joins paths such as `/` + `etc` → `/etc` and `foo/` + `bar` → `foo/bar`.
- **Reliable error handling**: Checks `errno` around `opendir()` and `readdir()`, reports failing paths to `stderr`, continues traversing sibling entries, and propagates a non-zero exit code.
- **TTY-aware color & optional CLI flags**: Defaults to automatic ANSI blue directory coloring (honoring `NO_COLOR`), with opt-in depth limiting, hidden-file filtering, lexicographic sorting, and classic box-drawing tree output.

## Requirements

- POSIX environment (Linux, macOS, or BSD)
- C11 compiler (`gcc` or `clang`)
- Optional: `cmake` >= 3.16 (for CMake builds and `ctest`)

## Building

### CMake

```bash
cmake -B build
cmake --build build
```

### With Sanitizers (GCC)

Build with AddressSanitizer and UndefinedBehaviorSanitizer enabled:

```bash
cmake -B build-asan -DENABLE_SANITIZERS=ON
cmake --build build-asan
```

### Direct Single-Command Compilation

```bash
mkdir -p build
cc -std=c11 -Wall -Wextra -O2 -Iinclude src/main.c src/tree_viewer.c -o build/tree_directory_viewer
```

## Usage

```bash
./build/tree_directory_viewer [OPTIONS] [PATH]
```

If `PATH` is omitted, it defaults to `.` (the current directory).

### Options

| Option | Description |
| --- | --- |
| `-h`, `--help` | Show help message and exit |
| `-V`, `--version` | Print version (`tree_directory_viewer 1.0.0`) and exit |
| `-L <depth>`, `--level <depth>` | Limit maximum recursion depth (positive integer `>= 1`; `--level=<depth>` also accepted) |
| `-H`, `--no-hidden` | Skip hidden entries (dotfiles) |
| `-s`, `--sort` | Sort directory entries lexicographically |
| `-t`, `--tree` | Render classic tree view with root header, UTF-8 box-drawing connectors (`├──`, `└──`, `│`), and directory/file summary counts |
| `--color=<auto\|always\|never>` | Control ANSI blue coloring for directories (default: `auto`, honors `NO_COLOR`; `--color <mode>` also accepted) |
| `--no-color` | Disable ANSI colors (alias for `--color=never`) |
| `--` | End of options |

### Exit Codes

| Code | Meaning |
| --- | --- |
| `0` | Success |
| `1` | Filesystem or runtime error (e.g., unreadable or missing directory) |
| `2` | CLI usage error (e.g., unknown option, invalid depth, or extra positional arguments) |

### Examples

Default video-style output (2-space indentation, raw `readdir()` order, directories colored blue on a TTY):

```bash
./build/tree_directory_viewer ./example
```

```text
CMakeLists.txt
include
  tree_viewer.h
src
  main.c
  tree_viewer.c
```

Sorted classic tree view with UTF-8 box-drawing connectors and summary counts:

```bash
./build/tree_directory_viewer --tree --sort ./example
```

```text
./example
├── CMakeLists.txt
├── include
│   └── tree_viewer.h
└── src
    ├── main.c
    └── tree_viewer.c

2 directories, 4 files
```

## Running Tests

After building with CMake, run the unit and CLI test suites with CTest:

```bash
ctest --test-dir build --output-on-failure
```

To run the same tests under ASan/UBSan:

```bash
ctest --test-dir build-asan --output-on-failure
```

## Project Layout

```text
.
├── CMakeLists.txt           # CMake build and CTest configuration
├── LICENSE                  # Apache License 2.0
├── README.md                # Project documentation
├── include/
│   └── tree_viewer.h        # Public library API declarations
├── src/
│   ├── main.c               # CLI option parsing and entrypoint
│   └── tree_viewer.c        # POSIX directory traversal and rendering
└── tests/
    ├── test_tree_viewer.c   # C unit tests for tree_viewer_lib
    └── test_cli.sh          # End-to-end CLI integration tests
```

## License

Licensed under the Apache License, Version 2.0. See [`LICENSE`](LICENSE) for details.
