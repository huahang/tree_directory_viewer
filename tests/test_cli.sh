#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 1 ]]; then
    echo "Usage: $0 <path-to-tree_directory_viewer-binary>" >&2
    exit 2
fi

BIN_RAW="$1"
if [[ ! -x "$BIN_RAW" ]]; then
    echo "Error: binary is not executable: $BIN_RAW" >&2
    exit 2
fi
BIN="$(cd "$(dirname "$BIN_RAW")" && pwd)/$(basename "$BIN_RAW")"

WORK_ROOT="$(mktemp -d /tmp/tdv_cli_test.XXXXXX)"
OUT_FILE="$WORK_ROOT/.stdout"
ERR_FILE="$WORK_ROOT/.stderr"
LAST_RC=0

cleanup() {
    if [[ -n "${WORK_ROOT:-}" && -d "$WORK_ROOT" ]]; then
        chmod -R u+rwx "$WORK_ROOT" 2>/dev/null || true
        rm -rf "$WORK_ROOT"
    fi
}
trap cleanup EXIT

PASS_COUNT=0
FAIL_COUNT=0

pass() {
    PASS_COUNT=$((PASS_COUNT + 1))
    echo "[PASS] $1"
}

fail() {
    FAIL_COUNT=$((FAIL_COUNT + 1))
    echo "[FAIL] $1" >&2
    if [[ -n "${2:-}" ]]; then
        echo "  detail: $2" >&2
    fi
}

run_cli() {
    LAST_RC=0
    "$@" >"$OUT_FILE" 2>"$ERR_FILE" || LAST_RC=$?
}

run_cli_in_dir() {
    local dir="$1"
    shift
    LAST_RC=0
    ( cd "$dir" && "$@" ) >"$OUT_FILE" 2>"$ERR_FILE" || LAST_RC=$?
}

run_cli_to_dev_full() {
    LAST_RC=0
    "$@" >/dev/full 2>"$ERR_FILE" || LAST_RC=$?
}

assert_rc() {
    local test_name="$1"
    local expected="$2"
    if [[ "$LAST_RC" -ne "$expected" ]]; then
        fail "$test_name" "expected exit $expected, got $LAST_RC (stderr: $(cat "$ERR_FILE"))"
        return 1
    fi
    return 0
}

assert_stdout_eq() {
    local test_name="$1"
    local expected="$2"
    local exp_file="$WORK_ROOT/.expected"
    printf '%s' "$expected" >"$exp_file"
    if ! cmp -s "$OUT_FILE" "$exp_file"; then
        fail "$test_name" "stdout mismatch:
--- expected ---
$(cat -v "$exp_file")
--- actual ---
$(cat -v "$OUT_FILE")"
        return 1
    fi
    return 0
}

assert_stdout_empty() {
    local test_name="$1"
    if [[ -s "$OUT_FILE" ]]; then
        fail "$test_name" "expected empty stdout, got: $(cat -v "$OUT_FILE")"
        return 1
    fi
    return 0
}

assert_stdout_nonempty() {
    local test_name="$1"
    if [[ ! -s "$OUT_FILE" ]]; then
        fail "$test_name" "expected non-empty stdout, but stdout was empty"
        return 1
    fi
    return 0
}

assert_stderr_empty() {
    local test_name="$1"
    if [[ -s "$ERR_FILE" ]]; then
        fail "$test_name" "expected empty stderr, got: $(cat "$ERR_FILE")"
        return 1
    fi
    return 0
}

assert_stderr_nonempty() {
    local test_name="$1"
    if [[ ! -s "$ERR_FILE" ]]; then
        fail "$test_name" "expected diagnostic on stderr, but stderr was empty"
        return 1
    fi
    return 0
}

assert_file_contains() {
    local test_name="$1"
    local file="$2"
    local needle="$3"
    if ! grep -Fq -- "$needle" "$file"; then
        fail "$test_name" "expected '$needle' in $file, got: $(cat -v "$file")"
        return 1
    fi
    return 0
}

assert_file_not_contains() {
    local test_name="$1"
    local file="$2"
    local needle="$3"
    if grep -Fq -- "$needle" "$file"; then
        fail "$test_name" "unexpected '$needle' in $file, got: $(cat -v "$file")"
        return 1
    fi
    return 0
}

assert_line_absent() {
    local test_name="$1"
    local file="$2"
    local line="$3"
    if grep -Fxq -- "$line" "$file"; then
        fail "$test_name" "unexpected exact line '$line' in $file"
        return 1
    fi
    return 0
}

ANSI_BLUE=$'\033[0;34m'
ANSI_RESET=$'\033[0m'

# ----------------------------------------------------------------------------
# Build shared fixture directories
# ----------------------------------------------------------------------------
CHAIN_DIR="$WORK_ROOT/chain"
mkdir -p "$CHAIN_DIR/lvl1/lvl2/lvl3"
printf 'leaf' >"$CHAIN_DIR/lvl1/lvl2/lvl3/leaf.txt"

SAMPLE_DIR="$WORK_ROOT/sample"
mkdir -p "$SAMPLE_DIR/alpha/sub" "$SAMPLE_DIR/omega" "$SAMPLE_DIR/.secret"
printf 'a1' >"$SAMPLE_DIR/alpha/a1.txt"
printf 'deep' >"$SAMPLE_DIR/alpha/sub/deep.txt"
printf 'nh' >"$SAMPLE_DIR/alpha/.nested_dot"
printf 'b' >"$SAMPLE_DIR/beta.txt"
printf 'z' >"$SAMPLE_DIR/omega/z1.txt"
printf 'dot' >"$SAMPLE_DIR/.top_dot"
printf 'sec' >"$SAMPLE_DIR/.secret/hidden.txt"

EMPTY_DIR="$WORK_ROOT/empty"
mkdir -p "$EMPTY_DIR"

# ----------------------------------------------------------------------------
# 1. Help & Version flags
# ----------------------------------------------------------------------------
run_cli "$BIN" -h
if assert_rc "-h exit 0" 0 && assert_stderr_empty "-h stderr" && \
   assert_file_contains "-h usage" "$OUT_FILE" "Usage: tree_directory_viewer"; then
    pass "help_short"
fi

run_cli "$BIN" --help
if assert_rc "--help exit 0" 0 && assert_stderr_empty "--help stderr" && \
   assert_file_contains "--help usage" "$OUT_FILE" "Usage: tree_directory_viewer"; then
    pass "help_long"
fi

run_cli "$BIN" -V
if assert_rc "-V exit 0" 0 && assert_stderr_empty "-V stderr" && \
   assert_stdout_eq "-V stdout" $'tree_directory_viewer 1.0.0\n'; then
    pass "version_short"
fi

run_cli "$BIN" --version
if assert_rc "--version exit 0" 0 && assert_stderr_empty "--version stderr" && \
   assert_stdout_eq "--version stdout" $'tree_directory_viewer 1.0.0\n'; then
    pass "version_long"
fi

# ----------------------------------------------------------------------------
# 2. Default invocation (no args -> '.') & explicit path arg + trailing slashes
# ----------------------------------------------------------------------------
run_cli_in_dir "$CHAIN_DIR" "$BIN"
if assert_rc "default cwd exit 0" 0 && assert_stderr_empty "default cwd stderr" && \
   assert_stdout_eq "default cwd stdout" $'lvl1\n  lvl2\n    lvl3\n      leaf.txt\n'; then
    pass "default_cwd_invocation"
fi

run_cli "$BIN" "$CHAIN_DIR"
if assert_rc "explicit path exit 0" 0 && assert_stderr_empty "explicit path stderr" && \
   assert_stdout_eq "explicit path stdout" $'lvl1\n  lvl2\n    lvl3\n      leaf.txt\n'; then
    pass "explicit_path_arg"
fi

run_cli "$BIN" "${CHAIN_DIR}///"
if assert_rc "trailing slashes exit 0" 0 && assert_stderr_empty "trailing slashes stderr" && \
   assert_stdout_eq "trailing slashes stdout" $'lvl1\n  lvl2\n    lvl3\n      leaf.txt\n'; then
    pass "trailing_slashes_arg"
fi

run_cli "$BIN" -L 1 "///"
if assert_rc "triple slash root exit 0" 0 && assert_stderr_empty "triple slash root stderr" && \
   assert_stdout_nonempty "triple slash root stdout" && \
   assert_file_not_contains "triple slash root no //" "$OUT_FILE" "//"; then
    pass "triple_slash_root_arg"
fi

# ----------------------------------------------------------------------------
# 3. Exact video-style output (2-space indent + ANSI blue under --color=always)
# ----------------------------------------------------------------------------
EXPECTED_VIDEO_COLOR="${ANSI_BLUE}lvl1${ANSI_RESET}"$'\n'"  ${ANSI_BLUE}lvl2${ANSI_RESET}"$'\n'"    ${ANSI_BLUE}lvl3${ANSI_RESET}"$'\n'"      leaf.txt"$'\n'
run_cli "$BIN" --color=always "$CHAIN_DIR"
if assert_rc "video color exit 0" 0 && assert_stderr_empty "video color stderr" && \
   assert_stdout_eq "video color exact output" "$EXPECTED_VIDEO_COLOR"; then
    pass "video_style_exact_output"
fi

# Default mode shows dotfiles, skips '.' and '..', no root header or footer
run_cli "$BIN" "$SAMPLE_DIR"
if assert_rc "default dotfiles exit 0" 0 && assert_stderr_empty "default dotfiles stderr" && \
   assert_file_contains "default shows .top_dot" "$OUT_FILE" ".top_dot" && \
   assert_file_contains "default shows .secret" "$OUT_FILE" ".secret" && \
   assert_file_contains "default shows .nested_dot" "$OUT_FILE" "  .nested_dot" && \
   assert_file_not_contains "default no root header" "$OUT_FILE" "$SAMPLE_DIR" && \
   assert_file_not_contains "default no footer" "$OUT_FILE" "directories" && \
   assert_line_absent "default skips ." "$OUT_FILE" "." && \
   assert_line_absent "default skips .." "$OUT_FILE" ".."; then
    pass "default_mode_dotfiles_and_minimal_format"
fi

# ----------------------------------------------------------------------------
# 4. Flags: -L / --level, -H / --no-hidden, -s / --sort, -t / --tree, combined
# ----------------------------------------------------------------------------
run_cli "$BIN" -s -H -L 1 "$SAMPLE_DIR"
if assert_rc "-s -H -L 1 exit 0" 0 && assert_stderr_empty "-s -H -L 1 stderr" && \
   assert_stdout_eq "-s -H -L 1 stdout" $'alpha\nbeta.txt\nomega\n'; then
    pass "flag_level_1_no_hidden_sort"
fi

run_cli "$BIN" --sort --no-hidden --level 2 "$SAMPLE_DIR"
if assert_rc "--level 2 exit 0" 0 && assert_stderr_empty "--level 2 stderr" && \
   assert_stdout_eq "--level 2 stdout" $'alpha\n  a1.txt\n  sub\nbeta.txt\nomega\n  z1.txt\n'; then
    pass "flag_long_level_2"
fi

run_cli "$BIN" --sort --no-hidden --level=2 "$SAMPLE_DIR"
if assert_rc "--level=2 exit 0" 0 && assert_stderr_empty "--level=2 stderr" && \
   assert_stdout_eq "--level=2 stdout" $'alpha\n  a1.txt\n  sub\nbeta.txt\nomega\n  z1.txt\n'; then
    pass "flag_long_level_eq_2"
fi

run_cli "$BIN" -Hst "$SAMPLE_DIR"
EXPECTED_TREE_NO_HIDDEN="${SAMPLE_DIR}"$'\n'
EXPECTED_TREE_NO_HIDDEN+="├── alpha"$'\n'
EXPECTED_TREE_NO_HIDDEN+="│   ├── a1.txt"$'\n'
EXPECTED_TREE_NO_HIDDEN+="│   └── sub"$'\n'
EXPECTED_TREE_NO_HIDDEN+="│       └── deep.txt"$'\n'
EXPECTED_TREE_NO_HIDDEN+="├── beta.txt"$'\n'
EXPECTED_TREE_NO_HIDDEN+="└── omega"$'\n'
EXPECTED_TREE_NO_HIDDEN+="    └── z1.txt"$'\n'
EXPECTED_TREE_NO_HIDDEN+=$'\n'"3 directories, 4 files"$'\n'
if assert_rc "-Hst exit 0" 0 && assert_stderr_empty "-Hst stderr" && \
   assert_stdout_eq "-Hst exact tree stdout" "$EXPECTED_TREE_NO_HIDDEN"; then
    pass "combined_short_flags_Hst"
fi

run_cli "$BIN" -HstL 2 "$SAMPLE_DIR"
EXPECTED_TREE_L2="${SAMPLE_DIR}"$'\n'
EXPECTED_TREE_L2+="├── alpha"$'\n'
EXPECTED_TREE_L2+="│   ├── a1.txt"$'\n'
EXPECTED_TREE_L2+="│   └── sub"$'\n'
EXPECTED_TREE_L2+="├── beta.txt"$'\n'
EXPECTED_TREE_L2+="└── omega"$'\n'
EXPECTED_TREE_L2+="    └── z1.txt"$'\n'
EXPECTED_TREE_L2+=$'\n'"3 directories, 3 files"$'\n'
if assert_rc "-HstL 2 exit 0" 0 && assert_stderr_empty "-HstL 2 stderr" && \
   assert_stdout_eq "-HstL 2 stdout" "$EXPECTED_TREE_L2"; then
    pass "combined_short_flags_HstL_space"
fi

run_cli "$BIN" -HstL1 "$SAMPLE_DIR"
EXPECTED_TREE_L1="${SAMPLE_DIR}"$'\n'
EXPECTED_TREE_L1+="├── alpha"$'\n'
EXPECTED_TREE_L1+="├── beta.txt"$'\n'
EXPECTED_TREE_L1+="└── omega"$'\n'
EXPECTED_TREE_L1+=$'\n'"2 directories, 1 file"$'\n'
if assert_rc "-HstL1 exit 0" 0 && assert_stderr_empty "-HstL1 stderr" && \
   assert_stdout_eq "-HstL1 stdout" "$EXPECTED_TREE_L1"; then
    pass "combined_short_flags_HstL1_attached"
fi

# Tree mode on empty directory + colorized root header
run_cli "$BIN" --tree --color=always "$EMPTY_DIR"
if assert_rc "empty tree color exit 0" 0 && assert_stderr_empty "empty tree color stderr" && \
   assert_stdout_eq "empty tree color stdout" "${ANSI_BLUE}${EMPTY_DIR}${ANSI_RESET}"$'\n\n'"0 directories, 0 files"$'\n'; then
    pass "tree_mode_empty_colored_root"
fi

# ----------------------------------------------------------------------------
# 5. Color options: --color=always/never/auto, --color <mode>, --no-color
# ----------------------------------------------------------------------------
run_cli "$BIN" --color always "$CHAIN_DIR"
if assert_rc "--color always exit 0" 0 && assert_stdout_eq "--color always" "$EXPECTED_VIDEO_COLOR"; then
    pass "color_space_always"
fi

run_cli "$BIN" --color=never "$CHAIN_DIR"
if assert_rc "--color=never exit 0" 0 && assert_stdout_eq "--color=never" $'lvl1\n  lvl2\n    lvl3\n      leaf.txt\n'; then
    pass "color_eq_never"
fi

run_cli "$BIN" --color=auto "$CHAIN_DIR"
if assert_rc "--color=auto pipe exit 0" 0 && assert_stdout_eq "--color=auto pipe" $'lvl1\n  lvl2\n    lvl3\n      leaf.txt\n'; then
    pass "color_eq_auto_non_tty"
fi

run_cli "$BIN" --color=always --no-color "$CHAIN_DIR"
if assert_rc "--no-color overrides always" 0 && assert_stdout_eq "--no-color override" $'lvl1\n  lvl2\n    lvl3\n      leaf.txt\n'; then
    pass "no_color_override"
fi

run_cli "$BIN" --no-color --color=always "$CHAIN_DIR"
if assert_rc "--color=always overrides --no-color" 0 && assert_stdout_eq "always override" "$EXPECTED_VIDEO_COLOR"; then
    pass "color_always_override"
fi

# ----------------------------------------------------------------------------
# 6. Real PTY auto-color & NO_COLOR tests using python3 pty module
# ----------------------------------------------------------------------------
if python3 - "$BIN" "$CHAIN_DIR" <<'PYEOF'
import errno
import os
import pty
import subprocess
import sys

bin_path = sys.argv[1]
target_dir = sys.argv[2]

ANSI_BLUE_LVL1 = b"\x1b[0;34mlvl1\x1b[0m"
ANSI_ESC = b"\x1b["

def run_in_pty(args, env_overrides):
    env = os.environ.copy()
    env.pop("NO_COLOR", None)
    for k, v in env_overrides.items():
        if v is None:
            env.pop(k, None)
        else:
            env[k] = v

    master_fd, slave_fd = pty.openpty()
    try:
        proc = subprocess.Popen(
            [bin_path] + args,
            stdin=slave_fd,
            stdout=slave_fd,
            stderr=slave_fd,
            env=env,
            close_fds=True,
        )
    finally:
        os.close(slave_fd)

    chunks = []
    try:
        while True:
            try:
                data = os.read(master_fd, 4096)
                if not data:
                    break
                chunks.append(data)
            except OSError as exc:
                if exc.errno == errno.EIO:
                    break
                raise
    finally:
        os.close(master_fd)

    rc = proc.wait()
    return rc, b"".join(chunks)

def run_in_pipe(args, env_overrides):
    env = os.environ.copy()
    env.pop("NO_COLOR", None)
    for k, v in env_overrides.items():
        if v is None:
            env.pop(k, None)
        else:
            env[k] = v
    proc = subprocess.run(
        [bin_path] + args,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        env=env,
        check=False,
    )
    return proc.returncode, proc.stdout, proc.stderr

# 1. TTY + default (NO_COLOR unset) -> emits ANSI blue
rc, out = run_in_pty([target_dir], {})
assert rc == 0, f"TTY default rc={rc}"
assert ANSI_BLUE_LVL1 in out, f"TTY default missing ANSI blue: {out!r}"

# 2. TTY + --color=auto (NO_COLOR unset) -> emits ANSI blue
rc, out = run_in_pty(["--color=auto", target_dir], {})
assert rc == 0, f"TTY auto rc={rc}"
assert ANSI_BLUE_LVL1 in out, f"TTY auto missing ANSI blue: {out!r}"

# 3. TTY + NO_COLOR=1 -> suppresses ANSI blue
rc, out = run_in_pty([target_dir], {"NO_COLOR": "1"})
assert rc == 0, f"TTY NO_COLOR=1 rc={rc}"
assert ANSI_ESC not in out, f"TTY NO_COLOR=1 unexpectedly emitted ANSI: {out!r}"
assert b"lvl1" in out and b"leaf.txt" in out, f"TTY NO_COLOR=1 missing output: {out!r}"

# 4. TTY + NO_COLOR="" (empty) -> emits ANSI blue
rc, out = run_in_pty([target_dir], {"NO_COLOR": ""})
assert rc == 0, f"TTY NO_COLOR='' rc={rc}"
assert ANSI_BLUE_LVL1 in out, f"TTY NO_COLOR='' missing ANSI blue: {out!r}"

# 5. TTY + --no-color -> suppresses ANSI blue
rc, out = run_in_pty(["--no-color", target_dir], {})
assert rc == 0, f"TTY --no-color rc={rc}"
assert ANSI_ESC not in out, f"TTY --no-color unexpectedly emitted ANSI: {out!r}"

# 6. TTY + NO_COLOR=1 + --color=always -> emits ANSI blue
rc, out = run_in_pty(["--color=always", target_dir], {"NO_COLOR": "1"})
assert rc == 0, f"TTY always+NO_COLOR rc={rc}"
assert ANSI_BLUE_LVL1 in out, f"TTY always+NO_COLOR missing ANSI blue: {out!r}"

# 7. Non-TTY pipe + default -> suppresses ANSI blue
rc, out, err = run_in_pipe([target_dir], {})
assert rc == 0 and err == b"", f"Pipe default rc={rc}, err={err!r}"
assert ANSI_ESC not in out, f"Pipe default unexpectedly emitted ANSI: {out!r}"

# 8. Non-TTY pipe + --color=always (even with NO_COLOR=1) -> emits ANSI blue
rc, out, err = run_in_pipe(["--color=always", target_dir], {"NO_COLOR": "1"})
assert rc == 0 and err == b"", f"Pipe always rc={rc}, err={err!r}"
assert ANSI_BLUE_LVL1 in out, f"Pipe always missing ANSI blue: {out!r}"
PYEOF
then
    pass "pty_and_pipe_color_and_no_color"
else
    fail "pty_and_pipe_color_and_no_color" "python3 PTY/pipe color test script failed"
fi

# ----------------------------------------------------------------------------
# 7. '--' option terminator with directory named '-dashdir'
# ----------------------------------------------------------------------------
DASH_PARENT="$WORK_ROOT/dash_parent"
mkdir -p "$DASH_PARENT/-dashdir"
printf 'w' >"$DASH_PARENT/-dashdir/-weird"
printf 'a' >"$DASH_PARENT/-dashdir/alpha.txt"

run_cli_in_dir "$DASH_PARENT" "$BIN" --sort -- -dashdir
if assert_rc "-- terminator exit 0" 0 && assert_stderr_empty "-- terminator stderr" && \
   assert_stdout_eq "-- terminator stdout" $'-weird\nalpha.txt\n'; then
    pass "double_dash_option_terminator"
fi

run_cli_in_dir "$DASH_PARENT" "$BIN" -st --color=never -- -dashdir
if assert_rc "-- terminator tree exit 0" 0 && assert_stderr_empty "-- terminator tree stderr" && \
   assert_stdout_eq "-- terminator tree stdout" $'-dashdir\n├── -weird\n└── alpha.txt\n\n0 directories, 2 files\n'; then
    pass "double_dash_option_terminator_tree"
fi

# ----------------------------------------------------------------------------
# 8. Invalid CLI options, depth, color, and extra positional arguments -> exit 2
# ----------------------------------------------------------------------------
check_usage_error() {
    local label="$1"
    shift
    run_cli "$BIN" "$@"
    if assert_rc "$label exit 2" 2 && assert_stderr_nonempty "$label stderr"; then
        pass "$label"
    fi
}

check_usage_error "invalid_long_option" --unknown-flag
check_usage_error "invalid_short_option" -z
check_usage_error "invalid_combined_short_option" -sz
check_usage_error "missing_L_arg" -L
check_usage_error "missing_level_arg" --level
check_usage_error "missing_color_arg" --color
check_usage_error "invalid_depth_zero" -L 0 "$CHAIN_DIR"
check_usage_error "invalid_depth_negative" -L -1 "$CHAIN_DIR"
check_usage_error "invalid_depth_alpha" -L abc "$CHAIN_DIR"
check_usage_error "invalid_depth_trailing_chars" --level=2abc "$CHAIN_DIR"
check_usage_error "invalid_depth_empty" --level= "$CHAIN_DIR"
check_usage_error "invalid_depth_overflow" --level=99999999999999999999999999999999999999 "$CHAIN_DIR"
check_usage_error "invalid_color_eq_purple" --color=purple "$CHAIN_DIR"
check_usage_error "invalid_color_space_purple" --color purple "$CHAIN_DIR"
check_usage_error "invalid_color_empty" --color= "$CHAIN_DIR"
check_usage_error "multiple_positional_paths" "$CHAIN_DIR" "$EMPTY_DIR"

# ----------------------------------------------------------------------------
# 9. Runtime errors (exit 1), symlink roots/loops, and /dev/full write errors
# ----------------------------------------------------------------------------
MISSING_PATH="$WORK_ROOT/does_not_exist_dir"
run_cli "$BIN" "$MISSING_PATH"
if assert_rc "nonexistent path exit 1" 1 && \
   assert_stdout_empty "nonexistent path stdout" && \
   assert_file_contains "nonexistent path stderr" "$ERR_FILE" "$MISSING_PATH"; then
    pass "nonexistent_path_exit_1"
fi

run_cli "$BIN" --tree "$MISSING_PATH"
if assert_rc "nonexistent tree path exit 1" 1 && \
   assert_stdout_empty "nonexistent tree path stdout" && \
   assert_file_contains "nonexistent tree path stderr" "$ERR_FILE" "$MISSING_PATH"; then
    pass "nonexistent_path_tree_empty_stdout"
fi

REG_FILE="$WORK_ROOT/regular_file.txt"
printf 'plain' >"$REG_FILE"
run_cli "$BIN" "$REG_FILE"
if assert_rc "regular file root exit 1" 1 && \
   assert_stdout_empty "regular file root stdout" && \
   assert_file_contains "regular file stderr" "$ERR_FILE" "$REG_FILE"; then
    pass "regular_file_root_exit_1"
fi

run_cli "$BIN" --tree "$REG_FILE"
if assert_rc "regular file tree root exit 1" 1 && \
   assert_stdout_empty "regular file tree root stdout" && \
   assert_file_contains "regular file tree stderr" "$ERR_FILE" "$REG_FILE"; then
    pass "regular_file_root_tree_empty_stdout"
fi

run_cli "$BIN" ""
if assert_rc "empty path exit 1" 1 && \
   assert_stdout_empty "empty path stdout" && \
   assert_stderr_nonempty "empty path stderr"; then
    pass "empty_path_default_exit_1"
fi

run_cli "$BIN" --tree ""
if assert_rc "empty path tree exit 1" 1 && \
   assert_stdout_empty "empty path tree stdout" && \
   assert_stderr_nonempty "empty path tree stderr"; then
    pass "empty_path_tree_exit_1"
fi

if [[ "$(id -u)" -ne 0 ]]; then
    PERM_DIR="$WORK_ROOT/perm_test"
    mkdir -p "$PERM_DIR/b_locked"
    printf '1' >"$PERM_DIR/a_before.txt"
    printf 's' >"$PERM_DIR/b_locked/secret.txt"
    printf '2' >"$PERM_DIR/c_after.txt"
    chmod 000 "$PERM_DIR/b_locked"

    run_cli "$BIN" --sort "$PERM_DIR"
    if assert_rc "unreadable subdir exit 1" 1 && \
       assert_file_contains "unreadable subdir stderr path" "$ERR_FILE" "$PERM_DIR/b_locked" && \
       assert_stdout_eq "unreadable subdir siblings preserved" $'a_before.txt\nb_locked\nc_after.txt\n'; then
        pass "unreadable_subdir_exit_1_and_continues"
    fi

    # Unreadable root directory in default and --tree modes -> exit 1, empty stdout
    run_cli "$BIN" "$PERM_DIR/b_locked"
    if assert_rc "unreadable root exit 1" 1 && \
       assert_stdout_empty "unreadable root stdout" && \
       assert_file_contains "unreadable root stderr" "$ERR_FILE" "$PERM_DIR/b_locked"; then
        pass "unreadable_root_default_empty_stdout"
    fi

    run_cli "$BIN" --tree "$PERM_DIR/b_locked"
    if assert_rc "unreadable tree root exit 1" 1 && \
       assert_stdout_empty "unreadable tree root stdout" && \
       assert_file_contains "unreadable tree root stderr" "$ERR_FILE" "$PERM_DIR/b_locked"; then
        pass "unreadable_root_tree_empty_stdout"
    fi

    chmod 700 "$PERM_DIR/b_locked"
else
    echo "[SKIP] unreadable_subdir_and_root_tests (running as root)"
fi

LOOP_DIR="$WORK_ROOT/symlink_loops"
mkdir -p "$LOOP_DIR/sub"
printf 'real' >"$LOOP_DIR/real.txt"
printf 'in' >"$LOOP_DIR/sub/inside.txt"
ln -s "$LOOP_DIR" "$LOOP_DIR/sub/root_loop"
ln -s ".." "$LOOP_DIR/sub/parent_loop"
ln -s "self_loop" "$LOOP_DIR/self_loop"
ln -s "sub" "$LOOP_DIR/dir_link"
ln -s "missing_target" "$LOOP_DIR/dangling"

run_cli "$BIN" --sort --color=always "$LOOP_DIR"
if assert_rc "symlink loop exit 0" 0 && assert_stderr_empty "symlink loop stderr" && \
   assert_file_contains "symlink loop lists real sub blue" "$OUT_FILE" "${ANSI_BLUE}sub${ANSI_RESET}" && \
   assert_file_not_contains "symlink dir_link not blue" "$OUT_FILE" "${ANSI_BLUE}dir_link${ANSI_RESET}" && \
   assert_file_contains "symlink loop lists self_loop" "$OUT_FILE" "self_loop" && \
   assert_file_contains "symlink loop lists parent_loop" "$OUT_FILE" "  parent_loop"; then
    pass "symlink_loop_safe_exit_0"
fi

# Symlink root paths: dir symlink traversed (interior symlinks still not followed),
# dangling & file symlinks rejected in --tree mode with empty stdout.
SYM_ROOT_DIR="$WORK_ROOT/symlink_roots"
mkdir -p "$SYM_ROOT_DIR"
ln -s "$LOOP_DIR" "$SYM_ROOT_DIR/dir_root_link"
ln -s "$REG_FILE" "$SYM_ROOT_DIR/file_root_link"
ln -s "$MISSING_PATH" "$SYM_ROOT_DIR/dangling_root_link"

run_cli "$BIN" --sort --color=always "$SYM_ROOT_DIR/dir_root_link"
if assert_rc "symlink dir root exit 0" 0 && assert_stderr_empty "symlink dir root stderr" && \
   assert_file_contains "symlink dir root sub blue" "$OUT_FILE" "${ANSI_BLUE}sub${ANSI_RESET}" && \
   assert_file_not_contains "symlink dir root interior link not blue" "$OUT_FILE" "${ANSI_BLUE}dir_link${ANSI_RESET}"; then
    pass "symlink_dir_root_traversed_safely"
fi

run_cli "$BIN" --tree "$SYM_ROOT_DIR/dangling_root_link"
if assert_rc "dangling symlink root tree exit 1" 1 && \
   assert_stdout_empty "dangling symlink root tree stdout" && \
   assert_file_contains "dangling symlink root tree stderr" "$ERR_FILE" "$SYM_ROOT_DIR/dangling_root_link"; then
    pass "dangling_symlink_root_tree_exit_1"
fi

run_cli "$BIN" --tree "$SYM_ROOT_DIR/file_root_link"
if assert_rc "file symlink root tree exit 1" 1 && \
   assert_stdout_empty "file symlink root tree stdout" && \
   assert_file_contains "file symlink root tree stderr" "$ERR_FILE" "$SYM_ROOT_DIR/file_root_link"; then
    pass "file_symlink_root_tree_exit_1"
fi

# Buffered output write errors (/dev/full)
if [[ -w /dev/full ]]; then
    check_dev_full_error() {
        local label="$1"
        shift
        run_cli_to_dev_full "$BIN" "$@"
        if assert_rc "$label exit 1" 1 && \
           assert_file_contains "$label write error stderr" "$ERR_FILE" "write error"; then
            pass "$label"
        fi
    }

    check_dev_full_error "dev_full_default_small" "$CHAIN_DIR"
    check_dev_full_error "dev_full_tree_small" --tree --sort "$CHAIN_DIR"
    check_dev_full_error "dev_full_help_short" -h
    check_dev_full_error "dev_full_help_long" --help
    check_dev_full_error "dev_full_version_short" -V
    check_dev_full_error "dev_full_version_long" --version
else
    echo "[SKIP] dev_full_write_error_tests (/dev/full not writable)"
fi

# ----------------------------------------------------------------------------
# Summary
# ----------------------------------------------------------------------------
echo ""
echo "CLI test summary: $PASS_COUNT passed, $FAIL_COUNT failed"
if [[ "$FAIL_COUNT" -ne 0 ]]; then
    exit 1
fi
exit 0
