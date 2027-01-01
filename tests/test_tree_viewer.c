#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif

#include "tree_viewer.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define ANSI_BLUE "\033[0;34m"
#define ANSI_RESET "\033[0m"

#define GLYPH_BRANCH "\xe2\x94\x9c\xe2\x94\x80\xe2\x94\x80 " /* "├── " */
#define GLYPH_LAST "\xe2\x94\x94\xe2\x94\x80\xe2\x94\x80 "   /* "└── " */
#define GLYPH_VERT "\xe2\x94\x82   "                         /* "│   " */
#define GLYPH_SPACE "    "                                   /* "    " */

static size_t g_tests_run = 0U;
static size_t g_tests_failed = 0U;
static size_t g_checks_run = 0U;
static size_t g_checks_failed = 0U;
static bool g_current_test_failed = false;

static void print_escaped(FILE *fp, const char *s) {
    if (s == NULL) {
        (void)fputs("(null)", fp);
        return;
    }
    (void)fputc('"', fp);
    for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; p++) {
        if (*p == '\n') {
            (void)fputs("\\n", fp);
        } else if (*p == '\r') {
            (void)fputs("\\r", fp);
        } else if (*p == '\t') {
            (void)fputs("\\t", fp);
        } else if (*p == 0x1bU) {
            (void)fputs("\\033", fp);
        } else if (*p == '\\' || *p == '"') {
            (void)fprintf(fp, "\\%c", (char)*p);
        } else if (*p < 0x20U || *p == 0x7fU) {
            (void)fprintf(fp, "\\x%02x", (unsigned int)*p);
        } else {
            (void)fputc((int)*p, fp);
        }
    }
    (void)fputc('"', fp);
}

static void record_failure(const char *file, int line, const char *msg) {
    g_checks_failed++;
    g_current_test_failed = true;
    (void)fprintf(stderr, "  FAIL %s:%d: %s\n", file, line, msg);
}

#define CHECK(cond)                                                     \
    do {                                                                \
        g_checks_run++;                                                 \
        if (!(cond)) {                                                  \
            record_failure(__FILE__, __LINE__, "condition failed: " #cond); \
        }                                                               \
    } while (0)

#define CHECK_EQ_INT(actual, expected)                                  \
    do {                                                                \
        g_checks_run++;                                                 \
        int a_val_ = (actual);                                          \
        int e_val_ = (expected);                                        \
        if (a_val_ != e_val_) {                                         \
            g_checks_failed++;                                          \
            g_current_test_failed = true;                               \
            (void)fprintf(stderr, "  FAIL %s:%d: %s == %d, expected %d\n", \
                          __FILE__, __LINE__, #actual, a_val_, e_val_); \
        }                                                               \
    } while (0)

#define CHECK_EQ_SIZE(actual, expected)                                 \
    do {                                                                \
        g_checks_run++;                                                 \
        size_t a_val_ = (actual);                                       \
        size_t e_val_ = (expected);                                     \
        if (a_val_ != e_val_) {                                         \
            g_checks_failed++;                                          \
            g_current_test_failed = true;                               \
            (void)fprintf(stderr, "  FAIL %s:%d: %s == %zu, expected %zu\n", \
                          __FILE__, __LINE__, #actual, a_val_, e_val_); \
        }                                                               \
    } while (0)

#define CHECK_STR_EQ(actual, expected)                                  \
    do {                                                                \
        g_checks_run++;                                                 \
        const char *a_str_ = (actual);                                  \
        const char *e_str_ = (expected);                                \
        if (a_str_ == NULL || e_str_ == NULL || strcmp(a_str_, e_str_) != 0) { \
            g_checks_failed++;                                          \
            g_current_test_failed = true;                               \
            (void)fprintf(stderr, "  FAIL %s:%d: %s mismatch\n    actual:   ", \
                          __FILE__, __LINE__, #actual);                 \
            print_escaped(stderr, a_str_);                              \
            (void)fputs("\n    expected: ", stderr);                    \
            print_escaped(stderr, e_str_);                              \
            (void)fputc('\n', stderr);                                  \
        }                                                               \
    } while (0)

#define CHECK_STR_CONTAINS(haystack, needle)                            \
    do {                                                                \
        g_checks_run++;                                                 \
        const char *h_str_ = (haystack);                                \
        const char *n_str_ = (needle);                                  \
        if (h_str_ == NULL || n_str_ == NULL || strstr(h_str_, n_str_) == NULL) { \
            g_checks_failed++;                                          \
            g_current_test_failed = true;                               \
            (void)fprintf(stderr, "  FAIL %s:%d: expected substring ", __FILE__, __LINE__); \
            print_escaped(stderr, n_str_);                              \
            (void)fputs(" in ", stderr);                                \
            print_escaped(stderr, h_str_);                              \
            (void)fputc('\n', stderr);                                  \
        }                                                               \
    } while (0)

#define CHECK_STR_NOT_CONTAINS(haystack, needle)                        \
    do {                                                                \
        g_checks_run++;                                                 \
        const char *h_str_ = (haystack);                                \
        const char *n_str_ = (needle);                                  \
        if (h_str_ == NULL || n_str_ == NULL || strstr(h_str_, n_str_) != NULL) { \
            g_checks_failed++;                                          \
            g_current_test_failed = true;                               \
            (void)fprintf(stderr, "  FAIL %s:%d: unexpected substring ", __FILE__, __LINE__); \
            print_escaped(stderr, n_str_);                              \
            (void)fputs(" in ", stderr);                                \
            print_escaped(stderr, h_str_);                              \
            (void)fputc('\n', stderr);                                  \
        }                                                               \
    } while (0)

static char *xstrdup(const char *s) {
    size_t n = strlen(s);
    char *copy = (char *)malloc(n + 1U);
    if (copy == NULL) {
        perror("malloc");
        exit(EXIT_FAILURE);
    }
    memcpy(copy, s, n + 1U);
    return copy;
}

static char *path_join(const char *a, const char *b) {
    size_t len_a = strlen(a);
    size_t len_b = strlen(b);
    bool need_sep = (len_a > 0U && a[len_a - 1U] != '/');
    size_t sep = need_sep ? 1U : 0U;
    char *buf = (char *)malloc(len_a + sep + len_b + 1U);
    if (buf == NULL) {
        perror("malloc");
        exit(EXIT_FAILURE);
    }
    memcpy(buf, a, len_a);
    if (need_sep) {
        buf[len_a] = '/';
    }
    memcpy(buf + len_a + sep, b, len_b + 1U);
    return buf;
}

static char *make_temp_dir(void) {
    char *tmpl = xstrdup("/tmp/tdv_unit_XXXXXX");
    if (mkdtemp(tmpl) == NULL) {
        perror("mkdtemp");
        free(tmpl);
        exit(EXIT_FAILURE);
    }
    return tmpl;
}

static void remove_tree_recursive(const char *target) {
    struct stat st;
    if (lstat(target, &st) != 0) {
        return;
    }

    if (S_ISDIR(st.st_mode)) {
        /* Restore permissions so chmod 000 test directories can always be removed. */
        (void)chmod(target, (mode_t)0700);
        DIR *dir = opendir(target);
        if (dir != NULL) {
            for (;;) {
                const struct dirent *dp = readdir(dir);
                if (dp == NULL) {
                    break;
                }
                if (strcmp(dp->d_name, ".") == 0 || strcmp(dp->d_name, "..") == 0) {
                    continue;
                }
                char *child = path_join(target, dp->d_name);
                remove_tree_recursive(child);
                free(child);
            }
            (void)closedir(dir);
        }
        (void)rmdir(target);
    } else {
        (void)unlink(target);
    }
}

static void mkdir_p_rel(const char *base, const char *rel) {
    char *full = path_join(base, rel);
    size_t base_len = strlen(base);
    size_t full_len = strlen(full);

    for (size_t i = base_len + 1U; i <= full_len; i++) {
        if (full[i] == '/' || full[i] == '\0') {
            char saved = full[i];
            full[i] = '\0';
            if (mkdir(full, (mode_t)0755) != 0 && errno != EEXIST) {
                perror("mkdir");
                free(full);
                exit(EXIT_FAILURE);
            }
            full[i] = saved;
        }
    }
    free(full);
}

static void write_file_rel(const char *base, const char *rel, const char *content) {
    char *full = path_join(base, rel);
    FILE *fp = fopen(full, "wb");
    if (fp == NULL) {
        perror("fopen");
        free(full);
        exit(EXIT_FAILURE);
    }
    if (content != NULL) {
        size_t len = strlen(content);
        if (len > 0U && fwrite(content, 1U, len, fp) != len) {
            perror("fwrite");
            (void)fclose(fp);
            free(full);
            exit(EXIT_FAILURE);
        }
    }
    if (fclose(fp) != 0) {
        perror("fclose");
        free(full);
        exit(EXIT_FAILURE);
    }
    free(full);
}

static void make_symlink_rel(const char *link_target, const char *base, const char *rel) {
    char *full = path_join(base, rel);
    if (symlink(link_target, full) != 0) {
        perror("symlink");
        free(full);
        exit(EXIT_FAILURE);
    }
    free(full);
}

static char *read_stream_all(FILE *fp) {
    if (fflush(fp) != 0 || fseek(fp, 0L, SEEK_END) != 0) {
        perror("fseek");
        exit(EXIT_FAILURE);
    }
    long end_pos = ftell(fp);
    if (end_pos < 0L) {
        perror("ftell");
        exit(EXIT_FAILURE);
    }
    size_t len = (size_t)end_pos;
    if (fseek(fp, 0L, SEEK_SET) != 0) {
        perror("fseek");
        exit(EXIT_FAILURE);
    }
    char *buf = (char *)malloc(len + 1U);
    if (buf == NULL) {
        perror("malloc");
        exit(EXIT_FAILURE);
    }
    if (len > 0U && fread(buf, 1U, len, fp) != len) {
        perror("fread");
        free(buf);
        exit(EXIT_FAILURE);
    }
    buf[len] = '\0';
    return buf;
}

static int run_walk_capture(const char *target_path,
                            const TreeOptions *opts_template,
                            TreeStats *stats,
                            char **out_text,
                            char **err_text) {
    FILE *out_fp = tmpfile();
    FILE *err_fp = tmpfile();
    if (out_fp == NULL || err_fp == NULL) {
        perror("tmpfile");
        if (out_fp != NULL) {
            (void)fclose(out_fp);
        }
        if (err_fp != NULL) {
            (void)fclose(err_fp);
        }
        exit(EXIT_FAILURE);
    }

    TreeOptions opts;
    if (opts_template != NULL) {
        opts = *opts_template;
    } else {
        tree_options_init(&opts);
    }
    opts.out = out_fp;
    opts.err = err_fp;

    int rc = tree_walk(target_path, &opts, stats);

    *out_text = read_stream_all(out_fp);
    *err_text = read_stream_all(err_fp);

    (void)fclose(out_fp);
    (void)fclose(err_fp);
    return rc;
}

typedef struct LineList {
    char **lines;
    size_t count;
} LineList;

static LineList split_lines(const char *text) {
    LineList list;
    list.lines = NULL;
    list.count = 0U;

    size_t cap = 0U;
    const char *p = text;
    while (*p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t len = (nl != NULL) ? (size_t)(nl - p) : strlen(p);

        if (list.count == cap) {
            size_t new_cap = (cap == 0U) ? 16U : cap * 2U;
            char **grown = (char **)realloc(list.lines, new_cap * sizeof(char *));
            if (grown == NULL) {
                perror("realloc");
                exit(EXIT_FAILURE);
            }
            list.lines = grown;
            cap = new_cap;
        }

        char *line = (char *)malloc(len + 1U);
        if (line == NULL) {
            perror("malloc");
            exit(EXIT_FAILURE);
        }
        memcpy(line, p, len);
        line[len] = '\0';
        list.lines[list.count++] = line;

        if (nl == NULL) {
            break;
        }
        p = nl + 1;
    }

    return list;
}

static void free_line_list(LineList *list) {
    for (size_t i = 0U; i < list->count; i++) {
        free(list->lines[i]);
    }
    free(list->lines);
    list->lines = NULL;
    list->count = 0U;
}

static ptrdiff_t find_exact_line(const LineList *list, const char *needle) {
    for (size_t i = 0U; i < list->count; i++) {
        if (strcmp(list->lines[i], needle) == 0) {
            return (ptrdiff_t)i;
        }
    }
    return -1;
}

/* -------------------------------------------------------------------------- */
/* Individual unit tests                                                      */
/* -------------------------------------------------------------------------- */

static void test_options_init(void) {
    /* Must safely ignore NULL. */
    tree_options_init(NULL);

    TreeOptions opts;
    opts.max_depth = 42U;
    opts.hide_hidden = true;
    opts.sort_entries = true;
    opts.tree_mode = true;
    opts.color_mode = TREE_COLOR_NEVER;
    opts.out = NULL;
    opts.err = NULL;

    tree_options_init(&opts);

    CHECK_EQ_SIZE(opts.max_depth, 0U);
    CHECK(!opts.hide_hidden);
    CHECK(!opts.sort_entries);
    CHECK(!opts.tree_mode);
    CHECK_EQ_INT((int)opts.color_mode, (int)TREE_COLOR_AUTO);
    CHECK(opts.out == stdout);
    CHECK(opts.err == stderr);
}

static void test_should_colorize(void) {
    const char *orig_no_color_env = getenv("NO_COLOR");
    char *saved_no_color = (orig_no_color_env != NULL) ? xstrdup(orig_no_color_env) : NULL;

    FILE *reg_fp = tmpfile();
    CHECK(reg_fp != NULL);
    if (reg_fp == NULL) {
        free(saved_no_color);
        return;
    }

    /* NO_COLOR unset */
    CHECK_EQ_INT(unsetenv("NO_COLOR"), 0);
    CHECK(tree_should_colorize(TREE_COLOR_ALWAYS, reg_fp));
    CHECK(tree_should_colorize(TREE_COLOR_ALWAYS, NULL));
    CHECK(!tree_should_colorize(TREE_COLOR_NEVER, reg_fp));
    CHECK(!tree_should_colorize(TREE_COLOR_NEVER, NULL));
    CHECK(!tree_should_colorize(TREE_COLOR_AUTO, NULL));
    CHECK(!tree_should_colorize(TREE_COLOR_AUTO, reg_fp));
    CHECK(!tree_should_colorize((TreeColorMode)99, reg_fp));

    /* Verify errno is preserved across isatty() on a non-TTY stream. */
    errno = EPIPE;
    CHECK(!tree_should_colorize(TREE_COLOR_AUTO, reg_fp));
    CHECK_EQ_INT(errno, EPIPE);

    /* NO_COLOR empty */
    CHECK_EQ_INT(setenv("NO_COLOR", "", 1), 0);
    CHECK(tree_should_colorize(TREE_COLOR_ALWAYS, reg_fp));
    CHECK(!tree_should_colorize(TREE_COLOR_NEVER, reg_fp));
    CHECK(!tree_should_colorize(TREE_COLOR_AUTO, reg_fp));
    CHECK(!tree_should_colorize(TREE_COLOR_AUTO, NULL));

    /* NO_COLOR non-empty */
    CHECK_EQ_INT(setenv("NO_COLOR", "1", 1), 0);
    CHECK(tree_should_colorize(TREE_COLOR_ALWAYS, reg_fp));
    CHECK(tree_should_colorize(TREE_COLOR_ALWAYS, NULL));
    CHECK(!tree_should_colorize(TREE_COLOR_NEVER, reg_fp));
    CHECK(!tree_should_colorize(TREE_COLOR_AUTO, reg_fp));
    CHECK(!tree_should_colorize(TREE_COLOR_AUTO, NULL));

    /* Real PTY tests for TREE_COLOR_AUTO + NO_COLOR semantics. */
    int master_fd = posix_openpt(O_RDWR | O_NOCTTY);
    if (master_fd >= 0) {
        if (grantpt(master_fd) == 0 && unlockpt(master_fd) == 0) {
            const char *slave_name = ptsname(master_fd);
            CHECK(slave_name != NULL);
            if (slave_name != NULL) {
                int slave_fd = open(slave_name, O_RDWR | O_NOCTTY);
                CHECK(slave_fd >= 0);
                if (slave_fd >= 0) {
                    FILE *tty_fp = fdopen(slave_fd, "w");
                    CHECK(tty_fp != NULL);
                    if (tty_fp != NULL) {
                        CHECK_EQ_INT(unsetenv("NO_COLOR"), 0);
                        CHECK(tree_should_colorize(TREE_COLOR_AUTO, tty_fp));
                        CHECK(!tree_should_colorize(TREE_COLOR_NEVER, tty_fp));
                        CHECK(tree_should_colorize(TREE_COLOR_ALWAYS, tty_fp));

                        CHECK_EQ_INT(setenv("NO_COLOR", "", 1), 0);
                        CHECK(tree_should_colorize(TREE_COLOR_AUTO, tty_fp));

                        CHECK_EQ_INT(setenv("NO_COLOR", "1", 1), 0);
                        CHECK(!tree_should_colorize(TREE_COLOR_AUTO, tty_fp));
                        CHECK(tree_should_colorize(TREE_COLOR_ALWAYS, tty_fp));

                        CHECK_EQ_INT(setenv("NO_COLOR", "0", 1), 0);
                        CHECK(!tree_should_colorize(TREE_COLOR_AUTO, tty_fp));

                        (void)fclose(tty_fp);
                    } else {
                        (void)close(slave_fd);
                    }
                }
            }
        }
        (void)close(master_fd);
    }

    (void)fclose(reg_fp);

    /* Restore original NO_COLOR environment state. */
    if (saved_no_color != NULL) {
        (void)setenv("NO_COLOR", saved_no_color, 1);
        free(saved_no_color);
    } else {
        (void)unsetenv("NO_COLOR");
    }
}

static void test_default_video_mode(void) {
    /* Part A: deterministic 4-level chain testing exact 2-space indentation & ANSI blue. */
    char *chain_root = make_temp_dir();
    mkdir_p_rel(chain_root, "lvl1/lvl2/lvl3");
    write_file_rel(chain_root, "lvl1/lvl2/lvl3/leaf.txt", "hello");

    TreeOptions opts;
    tree_options_init(&opts);
    opts.color_mode = TREE_COLOR_NEVER;

    TreeStats stats = {99U, 99U};
    char *out = NULL;
    char *err = NULL;
    int rc = run_walk_capture(chain_root, &opts, &stats, &out, &err);

    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_STR_EQ(out,
                 "lvl1\n"
                 "  lvl2\n"
                 "    lvl3\n"
                 "      leaf.txt\n");
    CHECK_EQ_SIZE(stats.directories, 3U);
    CHECK_EQ_SIZE(stats.files, 1U);
    free(out);
    free(err);

    /* Same chain with TREE_COLOR_ALWAYS: directories wrapped in ANSI blue, file plain. */
    opts.color_mode = TREE_COLOR_ALWAYS;
    rc = run_walk_capture(chain_root, &opts, &stats, &out, &err);

    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_STR_EQ(out,
                 ANSI_BLUE "lvl1" ANSI_RESET "\n"
                 "  " ANSI_BLUE "lvl2" ANSI_RESET "\n"
                 "    " ANSI_BLUE "lvl3" ANSI_RESET "\n"
                 "      leaf.txt\n");
    CHECK_EQ_SIZE(stats.directories, 3U);
    CHECK_EQ_SIZE(stats.files, 1U);
    free(out);
    free(err);
    remove_tree_recursive(chain_root);
    free(chain_root);

    /* Part B: multi-entry directory in raw default mode (dotfiles shown, . and .. skipped,
     * no root header, no trailing slash, no footer). */
    char *multi_root = make_temp_dir();
    write_file_rel(multi_root, ".dotfile", "a");
    write_file_rel(multi_root, "..twodots", "b");
    mkdir_p_rel(multi_root, ".dotdir");
    write_file_rel(multi_root, ".dotdir/.inner", "c");
    write_file_rel(multi_root, "plain.txt", "d");
    mkdir_p_rel(multi_root, "sub");
    write_file_rel(multi_root, "sub/child.txt", "e");

    tree_options_init(&opts);
    opts.color_mode = TREE_COLOR_ALWAYS;
    rc = run_walk_capture(multi_root, &opts, &stats, &out, &err);

    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, 2U);
    CHECK_EQ_SIZE(stats.files, 5U);
    CHECK_STR_NOT_CONTAINS(out, multi_root);
    CHECK_STR_NOT_CONTAINS(out, "directories");
    CHECK_STR_NOT_CONTAINS(out, "sub/");
    CHECK_STR_NOT_CONTAINS(out, ".dotdir/");

    LineList lines = split_lines(out);
    CHECK_EQ_SIZE(lines.count, 7U);
    CHECK(find_exact_line(&lines, ".") == -1);
    CHECK(find_exact_line(&lines, "..") == -1);
    CHECK(find_exact_line(&lines, ANSI_BLUE "." ANSI_RESET) == -1);
    CHECK(find_exact_line(&lines, ANSI_BLUE ".." ANSI_RESET) == -1);
    CHECK(find_exact_line(&lines, ".dotfile") >= 0);
    CHECK(find_exact_line(&lines, "..twodots") >= 0);
    CHECK(find_exact_line(&lines, "plain.txt") >= 0);

    ptrdiff_t dotdir_idx = find_exact_line(&lines, ANSI_BLUE ".dotdir" ANSI_RESET);
    CHECK(dotdir_idx >= 0);
    if (dotdir_idx >= 0 && (size_t)dotdir_idx + 1U < lines.count) {
        CHECK_STR_EQ(lines.lines[(size_t)dotdir_idx + 1U], "  .inner");
    }

    ptrdiff_t sub_idx = find_exact_line(&lines, ANSI_BLUE "sub" ANSI_RESET);
    CHECK(sub_idx >= 0);
    if (sub_idx >= 0 && (size_t)sub_idx + 1U < lines.count) {
        CHECK_STR_EQ(lines.lines[(size_t)sub_idx + 1U], "  child.txt");
    }

    free_line_list(&lines);
    free(out);
    free(err);
    remove_tree_recursive(multi_root);
    free(multi_root);
}

static void test_empty_directory(void) {
    char *root = make_temp_dir();

    /* Default mode: empty stdout */
    TreeOptions opts;
    tree_options_init(&opts);
    opts.color_mode = TREE_COLOR_ALWAYS;
    TreeStats stats = {123U, 456U};
    char *out = NULL;
    char *err = NULL;

    int rc = run_walk_capture(root, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(out, "");
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, 0U);
    CHECK_EQ_SIZE(stats.files, 0U);
    free(out);
    free(err);

    /* Sorted mode: empty stdout */
    opts.sort_entries = true;
    rc = run_walk_capture(root, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(out, "");
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, 0U);
    CHECK_EQ_SIZE(stats.files, 0U);
    free(out);
    free(err);

    /* Tree mode without color */
    opts.tree_mode = true;
    opts.color_mode = TREE_COLOR_NEVER;
    rc = run_walk_capture(root, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, 0U);
    CHECK_EQ_SIZE(stats.files, 0U);

    size_t exp_cap = strlen(root) + 64U;
    char *expected = (char *)malloc(exp_cap);
    CHECK(expected != NULL);
    if (expected != NULL) {
        (void)snprintf(expected, exp_cap, "%s\n\n0 directories, 0 files\n", root);
        CHECK_STR_EQ(out, expected);
        free(expected);
    }
    free(out);
    free(err);

    /* Tree mode with color: root header is blue */
    opts.color_mode = TREE_COLOR_ALWAYS;
    rc = run_walk_capture(root, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    expected = (char *)malloc(exp_cap + 32U);
    CHECK(expected != NULL);
    if (expected != NULL) {
        (void)snprintf(expected, exp_cap + 32U,
                       ANSI_BLUE "%s" ANSI_RESET "\n\n0 directories, 0 files\n", root);
        CHECK_STR_EQ(out, expected);
        free(expected);
    }
    free(out);
    free(err);

    remove_tree_recursive(root);
    free(root);
}

static void test_deep_nesting(void) {
    const size_t depth_count = 75U;
    char *root = make_temp_dir();

    /* Build 75 nested directories (d00/d01/.../d74/deep_leaf.txt) plus siblings
     * at depth 0 and depth 35 so PrefixStack exercises both '│   ' and '    '
     * across multiple dynamic resizes (16 -> 32 -> 64 -> 128). */
    char *cur = xstrdup(root);
    write_file_rel(root, "z_root_sib.txt", "root sibling");

    for (size_t i = 0U; i < depth_count; i++) {
        char name[16];
        (void)snprintf(name, sizeof(name), "d%02zu", i);
        char *next = path_join(cur, name);
        if (mkdir(next, (mode_t)0755) != 0) {
            perror("mkdir");
            free(next);
            free(cur);
            remove_tree_recursive(root);
            free(root);
            exit(EXIT_FAILURE);
        }
        if (i == 35U) {
            write_file_rel(next, "z_mid_sib.txt", "mid sibling");
        }
        free(cur);
        cur = next;
    }
    write_file_rel(cur, "deep_leaf.txt", "bottom");
    free(cur);

    /* Default streaming mode (also exercises multi-chunk write_indent: 75*2 = 150 spaces). */
    TreeOptions opts;
    tree_options_init(&opts);
    opts.color_mode = TREE_COLOR_NEVER;

    TreeStats stats;
    char *out = NULL;
    char *err = NULL;
    int rc = run_walk_capture(root, &opts, &stats, &out, &err);

    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, depth_count);
    CHECK_EQ_SIZE(stats.files, 3U);

    size_t spaces_needed = depth_count * 2U;
    const char *leaf_name = "deep_leaf.txt";
    char *expected_leaf_line = (char *)malloc(spaces_needed + strlen(leaf_name) + 1U);
    CHECK(expected_leaf_line != NULL);
    if (expected_leaf_line != NULL) {
        memset(expected_leaf_line, ' ', spaces_needed);
        memcpy(expected_leaf_line + spaces_needed, leaf_name, strlen(leaf_name) + 1U);

        LineList lines = split_lines(out);
        CHECK_EQ_SIZE(lines.count, depth_count + 3U);
        CHECK(find_exact_line(&lines, expected_leaf_line) >= 0);
        free_line_list(&lines);
        free(expected_leaf_line);
    }
    free(out);
    free(err);

    /* Tree mode with sorting: exercises dynamic PrefixStack growth (>= 75 deep). */
    opts.tree_mode = true;
    opts.sort_entries = true;
    rc = run_walk_capture(root, &opts, &stats, &out, &err);

    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, depth_count);
    CHECK_EQ_SIZE(stats.files, 3U);
    CHECK_STR_CONTAINS(out, "\n75 directories, 3 files\n");

    /* Build exact expected tree line for deep_leaf.txt:
     * Level 0 (d00) has sibling z_root_sib.txt -> GLYPH_VERT.
     * Levels 1..35 have no later sibling -> GLYPH_SPACE.
     * Level 36 (d36 inside d35) has sibling z_mid_sib.txt -> GLYPH_VERT.
     * Levels 37..74 have no later sibling -> GLYPH_SPACE.
     * deep_leaf.txt is last inside d74 -> GLYPH_LAST. */
    size_t max_line_len = depth_count * strlen(GLYPH_VERT) + strlen(GLYPH_LAST) + strlen(leaf_name) + 1U;
    char *expected_tree_leaf = (char *)malloc(max_line_len);
    CHECK(expected_tree_leaf != NULL);
    if (expected_tree_leaf != NULL) {
        expected_tree_leaf[0] = '\0';
        for (size_t i = 0U; i < depth_count; i++) {
            const char *seg = (i == 0U || i == 36U) ? GLYPH_VERT : GLYPH_SPACE;
            strcat(expected_tree_leaf, seg);
        }
        strcat(expected_tree_leaf, GLYPH_LAST);
        strcat(expected_tree_leaf, leaf_name);

        LineList lines = split_lines(out);
        CHECK(find_exact_line(&lines, expected_tree_leaf) >= 0);
        free_line_list(&lines);
        free(expected_tree_leaf);
    }

    free(out);
    free(err);
    remove_tree_recursive(root);
    free(root);
}

static void test_trailing_slashes(void) {
    char *root = make_temp_dir();
    mkdir_p_rel(root, "sub");
    write_file_rel(root, "sub/file.txt", "ok");

    char *one_slash = (char *)malloc(strlen(root) + 2U);
    char *three_slashes = (char *)malloc(strlen(root) + 4U);
    CHECK(one_slash != NULL && three_slashes != NULL);
    if (one_slash == NULL || three_slashes == NULL) {
        free(one_slash);
        free(three_slashes);
        remove_tree_recursive(root);
        free(root);
        return;
    }
    (void)snprintf(one_slash, strlen(root) + 2U, "%s/", root);
    (void)snprintf(three_slashes, strlen(root) + 4U, "%s///", root);

    TreeOptions opts;
    tree_options_init(&opts);
    opts.sort_entries = true;
    opts.color_mode = TREE_COLOR_NEVER;

    TreeStats stats;
    char *out = NULL;
    char *err = NULL;

    int rc = run_walk_capture(one_slash, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_STR_EQ(out, "sub\n  file.txt\n");
    CHECK_EQ_SIZE(stats.directories, 1U);
    CHECK_EQ_SIZE(stats.files, 1U);
    free(out);
    free(err);

    rc = run_walk_capture(three_slashes, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_STR_EQ(out, "sub\n  file.txt\n");
    CHECK_EQ_SIZE(stats.directories, 1U);
    CHECK_EQ_SIZE(stats.files, 1U);
    free(out);
    free(err);

    /* Verify join_path strips trailing slashes when forming diagnostic subpaths. */
    if (geteuid() != 0U) {
        mkdir_p_rel(root, "locked");
        char *locked_path = path_join(root, "locked");
        CHECK_EQ_INT(chmod(locked_path, (mode_t)0000), 0);

        rc = run_walk_capture(three_slashes, &opts, &stats, &out, &err);
        CHECK_EQ_INT(rc, 1);
        CHECK_STR_CONTAINS(err, locked_path);
        CHECK_STR_NOT_CONTAINS(err, "//");
        free(out);
        free(err);

        (void)chmod(locked_path, (mode_t)0700);
        free(locked_path);
    }

    /* Root directory "/" and "///" with max_depth=1 must succeed without double slashes. */
    tree_options_init(&opts);
    opts.max_depth = 1U;
    opts.color_mode = TREE_COLOR_NEVER;
    rc = run_walk_capture("/", &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK(stats.directories > 0U);
    CHECK_STR_NOT_CONTAINS(out, "//");
    free(out);
    free(err);

    rc = run_walk_capture("///", &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK(stats.directories > 0U);
    CHECK_STR_NOT_CONTAINS(out, "//");
    free(out);
    free(err);

    free(one_slash);
    free(three_slashes);
    remove_tree_recursive(root);
    free(root);
}

static void test_symlinks_and_loops(void) {
    char *root = make_temp_dir();
    write_file_rel(root, "real_file.txt", "content");
    mkdir_p_rel(root, "real_dir");
    write_file_rel(root, "real_dir/inside.txt", "inside");

    make_symlink_rel("real_file.txt", root, "link_to_file");
    make_symlink_rel("real_dir", root, "link_to_dir");
    make_symlink_rel("does_not_exist_target", root, "dangling_link");
    make_symlink_rel("self_loop", root, "self_loop");
    make_symlink_rel(".", root, "dot_loop");
    make_symlink_rel("..", root, "real_dir/ancestor_loop");
    make_symlink_rel(root, root, "real_dir/root_loop");

    /* 1. Default streaming mode with color */
    TreeOptions opts;
    tree_options_init(&opts);
    opts.color_mode = TREE_COLOR_ALWAYS;

    TreeStats stats;
    char *out = NULL;
    char *err = NULL;
    int rc = run_walk_capture(root, &opts, &stats, &out, &err);

    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, 1U);
    CHECK_EQ_SIZE(stats.files, 9U);
    CHECK_STR_CONTAINS(out, ANSI_BLUE "real_dir" ANSI_RESET "\n");
    CHECK_STR_NOT_CONTAINS(out, ANSI_BLUE "link_to_dir" ANSI_RESET);
    CHECK_STR_NOT_CONTAINS(out, ANSI_BLUE "self_loop" ANSI_RESET);
    CHECK_STR_NOT_CONTAINS(out, ANSI_BLUE "dot_loop" ANSI_RESET);
    CHECK_STR_NOT_CONTAINS(out, ANSI_BLUE "ancestor_loop" ANSI_RESET);
    CHECK_STR_NOT_CONTAINS(out, ANSI_BLUE "root_loop" ANSI_RESET);
    free(out);
    free(err);

    /* 2. Tree + sorted mode with color: verify exact layout and no symlink recursion */
    opts.sort_entries = true;
    opts.tree_mode = true;
    rc = run_walk_capture(root, &opts, &stats, &out, &err);

    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, 1U);
    CHECK_EQ_SIZE(stats.files, 9U);

    size_t exp_cap = strlen(root) + 512U;
    char *expected = (char *)malloc(exp_cap);
    CHECK(expected != NULL);
    if (expected != NULL) {
        (void)snprintf(
            expected, exp_cap,
            ANSI_BLUE "%s" ANSI_RESET "\n"
            GLYPH_BRANCH "dangling_link\n"
            GLYPH_BRANCH "dot_loop\n"
            GLYPH_BRANCH "link_to_dir\n"
            GLYPH_BRANCH "link_to_file\n"
            GLYPH_BRANCH ANSI_BLUE "real_dir" ANSI_RESET "\n"
            GLYPH_VERT GLYPH_BRANCH "ancestor_loop\n"
            GLYPH_VERT GLYPH_BRANCH "inside.txt\n"
            GLYPH_VERT GLYPH_LAST "root_loop\n"
            GLYPH_BRANCH "real_file.txt\n"
            GLYPH_LAST "self_loop\n"
            "\n1 directory, 9 files\n",
            root);
        CHECK_STR_EQ(out, expected);
        free(expected);
    }

    free(out);
    free(err);
    remove_tree_recursive(root);
    free(root);
}

static void test_unreadable_subdirectory(void) {
    if (geteuid() == 0U) {
        (void)fprintf(stdout, "  NOTE: skipping unreadable subdir check (running as root)\n");
        return;
    }

    char *root = make_temp_dir();
    write_file_rel(root, "a_before.txt", "before");
    mkdir_p_rel(root, "b_locked");
    write_file_rel(root, "b_locked/secret.txt", "secret");
    write_file_rel(root, "c_after.txt", "after");

    char *locked_path = path_join(root, "b_locked");
    CHECK_EQ_INT(chmod(locked_path, (mode_t)0000), 0);

    /* 1. Default streaming mode */
    TreeOptions opts;
    tree_options_init(&opts);
    opts.color_mode = TREE_COLOR_NEVER;

    TreeStats stats;
    char *out = NULL;
    char *err = NULL;
    int rc = run_walk_capture(root, &opts, &stats, &out, &err);

    CHECK_EQ_INT(rc, 1);
    CHECK_STR_CONTAINS(err, locked_path);
    CHECK_STR_CONTAINS(out, "a_before.txt\n");
    CHECK_STR_CONTAINS(out, "b_locked\n");
    CHECK_STR_CONTAINS(out, "c_after.txt\n");
    CHECK_STR_NOT_CONTAINS(out, "secret.txt");
    CHECK_EQ_SIZE(stats.directories, 1U);
    CHECK_EQ_SIZE(stats.files, 2U);
    free(out);
    free(err);

    /* 2. Sorted buffered mode */
    opts.sort_entries = true;
    rc = run_walk_capture(root, &opts, &stats, &out, &err);

    CHECK_EQ_INT(rc, 1);
    CHECK_STR_CONTAINS(err, locked_path);
    CHECK_STR_EQ(out, "a_before.txt\nb_locked\nc_after.txt\n");
    CHECK_EQ_SIZE(stats.directories, 1U);
    CHECK_EQ_SIZE(stats.files, 2U);
    free(out);
    free(err);

    /* 3. Tree + sorted mode */
    opts.tree_mode = true;
    rc = run_walk_capture(root, &opts, &stats, &out, &err);

    CHECK_EQ_INT(rc, 1);
    CHECK_STR_CONTAINS(err, locked_path);
    CHECK_STR_CONTAINS(out, GLYPH_BRANCH "a_before.txt\n");
    CHECK_STR_CONTAINS(out, GLYPH_BRANCH "b_locked\n");
    CHECK_STR_CONTAINS(out, GLYPH_LAST "c_after.txt\n");
    CHECK_STR_NOT_CONTAINS(out, "secret.txt");
    CHECK_STR_CONTAINS(out, "\n1 directory, 2 files\n");
    CHECK_EQ_SIZE(stats.directories, 1U);
    CHECK_EQ_SIZE(stats.files, 2U);
    free(out);
    free(err);

    /* Explicitly restore permissions before deleting. */
    CHECK_EQ_INT(chmod(locked_path, (mode_t)0700), 0);
    free(locked_path);
    remove_tree_recursive(root);
    free(root);
}

static void test_error_paths_and_null_args(void) {
    char *root = make_temp_dir();
    char *missing = path_join(root, "does_not_exist");
    char *reg_file = path_join(root, "not_a_dir.txt");
    write_file_rel(root, "not_a_dir.txt", "hello");

    TreeOptions opts;
    tree_options_init(&opts);
    opts.color_mode = TREE_COLOR_NEVER;

    /* Non-existent path */
    TreeStats stats = {55U, 66U};
    char *out = NULL;
    char *err = NULL;
    int rc = run_walk_capture(missing, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 1);
    CHECK_STR_EQ(out, "");
    CHECK_STR_CONTAINS(err, missing);
    CHECK_EQ_SIZE(stats.directories, 0U);
    CHECK_EQ_SIZE(stats.files, 0U);
    free(out);
    free(err);

    /* Regular file passed as root path */
    stats.directories = 11U;
    stats.files = 22U;
    rc = run_walk_capture(reg_file, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 1);
    CHECK_STR_EQ(out, "");
    CHECK_STR_CONTAINS(err, reg_file);
    CHECK_EQ_SIZE(stats.directories, 0U);
    CHECK_EQ_SIZE(stats.files, 0U);
    free(out);
    free(err);

    /* NULL path */
    stats.directories = 33U;
    stats.files = 44U;
    rc = run_walk_capture(NULL, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 1);
    CHECK_STR_EQ(out, "");
    CHECK_STR_CONTAINS(err, "(null)");
    CHECK_EQ_SIZE(stats.directories, 0U);
    CHECK_EQ_SIZE(stats.files, 0U);
    free(out);
    free(err);

    /* NULL stats pointer on valid directory */
    rc = run_walk_capture(root, &opts, NULL, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(out, "not_a_dir.txt\n");
    CHECK_STR_EQ(err, "");
    free(out);
    free(err);

    /* NULL options pointer -> uses safe defaults (writes to stdout).
     * Capture stdout via dup/dup2 into a tmpfile so unit test output stays clean. */
    char *null_opt_dir = make_temp_dir();
    mkdir_p_rel(null_opt_dir, "dir_a");
    write_file_rel(null_opt_dir, "dir_a/file_b.txt", "x");

    FILE *cap_fp = tmpfile();
    CHECK(cap_fp != NULL);
    if (cap_fp != NULL) {
        (void)fflush(stdout);
        int saved_stdout = dup(STDOUT_FILENO);
        CHECK(saved_stdout >= 0);
        if (saved_stdout >= 0) {
            CHECK(dup2(fileno(cap_fp), STDOUT_FILENO) >= 0);
            stats.directories = 7U;
            stats.files = 8U;
            rc = tree_walk(null_opt_dir, NULL, &stats);
            (void)fflush(stdout);
            (void)dup2(saved_stdout, STDOUT_FILENO);
            (void)close(saved_stdout);

            char *captured = read_stream_all(cap_fp);
            CHECK_EQ_INT(rc, 0);
            CHECK_STR_EQ(captured, "dir_a\n  file_b.txt\n");
            CHECK_EQ_SIZE(stats.directories, 1U);
            CHECK_EQ_SIZE(stats.files, 1U);
            free(captured);
        }
        (void)fclose(cap_fp);
    }

    /* Options with NULL out/err fields fall back safely to stdout/stderr. */
    char *empty_dir = make_temp_dir();
    tree_options_init(&opts);
    opts.out = NULL;
    opts.err = NULL;
    rc = tree_walk(empty_dir, &opts, &stats);
    CHECK_EQ_INT(rc, 0);
    CHECK_EQ_SIZE(stats.directories, 0U);
    CHECK_EQ_SIZE(stats.files, 0U);

    remove_tree_recursive(empty_dir);
    free(empty_dir);
    remove_tree_recursive(null_opt_dir);
    free(null_opt_dir);
    free(missing);
    free(reg_file);
    remove_tree_recursive(root);
    free(root);
}

static void test_max_depth(void) {
    char *root = make_temp_dir();
    write_file_rel(root, "top.txt", "0");
    mkdir_p_rel(root, "d1/d2/d3/d4");
    write_file_rel(root, "d1/f1.txt", "1");
    write_file_rel(root, "d1/d2/f2.txt", "2");
    write_file_rel(root, "d1/d2/d3/f3.txt", "3");
    write_file_rel(root, "d1/d2/d3/d4/f4.txt", "4");

    TreeOptions opts;
    TreeStats stats;
    char *out = NULL;
    char *err = NULL;

    /* Depth 1 (sorted) */
    tree_options_init(&opts);
    opts.sort_entries = true;
    opts.color_mode = TREE_COLOR_NEVER;
    opts.max_depth = 1U;
    int rc = run_walk_capture(root, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_STR_EQ(out, "d1\ntop.txt\n");
    CHECK_EQ_SIZE(stats.directories, 1U);
    CHECK_EQ_SIZE(stats.files, 1U);
    free(out);
    free(err);

    /* Depth 2 (sorted) */
    opts.max_depth = 2U;
    rc = run_walk_capture(root, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_STR_EQ(out,
                 "d1\n"
                 "  d2\n"
                 "  f1.txt\n"
                 "top.txt\n");
    CHECK_EQ_SIZE(stats.directories, 2U);
    CHECK_EQ_SIZE(stats.files, 2U);
    free(out);
    free(err);

    /* Depth 3 (sorted) */
    opts.max_depth = 3U;
    rc = run_walk_capture(root, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_STR_EQ(out,
                 "d1\n"
                 "  d2\n"
                 "    d3\n"
                 "    f2.txt\n"
                 "  f1.txt\n"
                 "top.txt\n");
    CHECK_EQ_SIZE(stats.directories, 3U);
    CHECK_EQ_SIZE(stats.files, 3U);
    free(out);
    free(err);

    /* Depth 0 = unlimited (sorted) */
    opts.max_depth = 0U;
    rc = run_walk_capture(root, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_STR_EQ(out,
                 "d1\n"
                 "  d2\n"
                 "    d3\n"
                 "      d4\n"
                 "        f4.txt\n"
                 "      f3.txt\n"
                 "    f2.txt\n"
                 "  f1.txt\n"
                 "top.txt\n");
    CHECK_EQ_SIZE(stats.directories, 4U);
    CHECK_EQ_SIZE(stats.files, 5U);
    free(out);
    free(err);

    /* Streaming mode (unsorted) depth 2 */
    tree_options_init(&opts);
    opts.color_mode = TREE_COLOR_NEVER;
    opts.max_depth = 2U;
    rc = run_walk_capture(root, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, 2U);
    CHECK_EQ_SIZE(stats.files, 2U);
    CHECK_STR_CONTAINS(out, "  d2\n");
    CHECK_STR_CONTAINS(out, "  f1.txt\n");
    CHECK_STR_NOT_CONTAINS(out, "d3");
    CHECK_STR_NOT_CONTAINS(out, "f2.txt");
    free(out);
    free(err);

    /* Tree mode depth 2 */
    opts.tree_mode = true;
    opts.sort_entries = true;
    opts.max_depth = 2U;
    rc = run_walk_capture(root, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, 2U);
    CHECK_EQ_SIZE(stats.files, 2U);
    CHECK_STR_CONTAINS(out,
                       GLYPH_BRANCH "d1\n"
                       GLYPH_VERT GLYPH_BRANCH "d2\n"
                       GLYPH_VERT GLYPH_LAST "f1.txt\n"
                       GLYPH_LAST "top.txt\n"
                       "\n2 directories, 2 files\n");
    free(out);
    free(err);

    remove_tree_recursive(root);
    free(root);
}

static void test_hide_hidden(void) {
    char *root = make_temp_dir();
    write_file_rel(root, ".env", "secret");
    write_file_rel(root, "..double", "two");
    mkdir_p_rel(root, ".git");
    write_file_rel(root, ".git/HEAD", "ref");
    write_file_rel(root, ".git/.internal", "int");
    mkdir_p_rel(root, "src");
    write_file_rel(root, "src/.nested_hidden", "nh");
    write_file_rel(root, "src/main.c", "code");
    write_file_rel(root, "README.md", "doc");

    TreeOptions opts;
    TreeStats stats;
    char *out = NULL;
    char *err = NULL;

    /* Default (hide_hidden = false) with sorting */
    tree_options_init(&opts);
    opts.sort_entries = true;
    opts.color_mode = TREE_COLOR_NEVER;
    int rc = run_walk_capture(root, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_STR_EQ(out,
                 "..double\n"
                 ".env\n"
                 ".git\n"
                 "  .internal\n"
                 "  HEAD\n"
                 "README.md\n"
                 "src\n"
                 "  .nested_hidden\n"
                 "  main.c\n");
    CHECK_EQ_SIZE(stats.directories, 2U);
    CHECK_EQ_SIZE(stats.files, 7U);
    free(out);
    free(err);

    /* hide_hidden = true with sorting */
    opts.hide_hidden = true;
    rc = run_walk_capture(root, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_STR_EQ(out,
                 "README.md\n"
                 "src\n"
                 "  main.c\n");
    CHECK_EQ_SIZE(stats.directories, 1U);
    CHECK_EQ_SIZE(stats.files, 2U);
    free(out);
    free(err);

    /* hide_hidden = true in default streaming mode */
    opts.sort_entries = false;
    rc = run_walk_capture(root, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, 1U);
    CHECK_EQ_SIZE(stats.files, 2U);
    CHECK_STR_NOT_CONTAINS(out, ".env");
    CHECK_STR_NOT_CONTAINS(out, "..double");
    CHECK_STR_NOT_CONTAINS(out, ".git");
    CHECK_STR_NOT_CONTAINS(out, ".nested_hidden");
    CHECK_STR_CONTAINS(out, "README.md\n");
    CHECK_STR_CONTAINS(out, "  main.c\n");
    free(out);
    free(err);

    remove_tree_recursive(root);
    free(root);
}

static void test_sort_entries_and_entry_list_growth(void) {
    char *root = make_temp_dir();

    /* Create > 32 entries in mixed order to force EntryList realloc (16 -> 32 -> 64)
     * and verify exact strcmp lexicographical ordering. */
    write_file_rel(root, "z.txt", "");
    write_file_rel(root, "a.txt", "");
    write_file_rel(root, "M.txt", "");
    write_file_rel(root, "2.txt", "");
    write_file_rel(root, "10.txt", "");
    mkdir_p_rel(root, "b_dir");
    write_file_rel(root, "b_dir/z_child.txt", "");
    write_file_rel(root, "b_dir/a_child.txt", "");

    for (size_t i = 30U; i > 0U; i--) {
        char fname[32];
        (void)snprintf(fname, sizeof(fname), "f_%02zu.txt", i - 1U);
        write_file_rel(root, fname, "");
    }

    TreeOptions opts;
    tree_options_init(&opts);
    opts.sort_entries = true;
    opts.color_mode = TREE_COLOR_NEVER;

    TreeStats stats;
    char *out = NULL;
    char *err = NULL;
    int rc = run_walk_capture(root, &opts, &stats, &out, &err);

    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, 1U);
    CHECK_EQ_SIZE(stats.files, 37U);

    LineList lines = split_lines(out);
    CHECK_EQ_SIZE(lines.count, 38U);
    if (lines.count == 38U) {
        CHECK_STR_EQ(lines.lines[0], "10.txt");
        CHECK_STR_EQ(lines.lines[1], "2.txt");
        CHECK_STR_EQ(lines.lines[2], "M.txt");
        CHECK_STR_EQ(lines.lines[3], "a.txt");
        CHECK_STR_EQ(lines.lines[4], "b_dir");
        CHECK_STR_EQ(lines.lines[5], "  a_child.txt");
        CHECK_STR_EQ(lines.lines[6], "  z_child.txt");
        for (size_t i = 0U; i < 30U; i++) {
            char expected_name[32];
            (void)snprintf(expected_name, sizeof(expected_name), "f_%02zu.txt", i);
            CHECK_STR_EQ(lines.lines[7U + i], expected_name);
        }
        CHECK_STR_EQ(lines.lines[37], "z.txt");
    }

    free_line_list(&lines);
    free(out);
    free(err);
    remove_tree_recursive(root);
    free(root);
}

static void test_tree_mode_and_pluralization(void) {
    /* Rich multi-branch tree verifying all four UTF-8 glyphs & root coloring. */
    char *root = make_temp_dir();
    mkdir_p_rel(root, "alpha/sub");
    write_file_rel(root, "alpha/a1.txt", "");
    write_file_rel(root, "alpha/sub/deep.txt", "");
    write_file_rel(root, "beta.txt", "");
    mkdir_p_rel(root, "omega");
    write_file_rel(root, "omega/z1.txt", "");

    TreeOptions opts;
    tree_options_init(&opts);
    opts.tree_mode = true;
    opts.sort_entries = true;
    opts.color_mode = TREE_COLOR_NEVER;

    TreeStats stats;
    char *out = NULL;
    char *err = NULL;
    int rc = run_walk_capture(root, &opts, &stats, &out, &err);

    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, 3U);
    CHECK_EQ_SIZE(stats.files, 4U);

    size_t exp_cap = strlen(root) + 512U;
    char *expected = (char *)malloc(exp_cap);
    CHECK(expected != NULL);
    if (expected != NULL) {
        (void)snprintf(
            expected, exp_cap,
            "%s\n"
            GLYPH_BRANCH "alpha\n"
            GLYPH_VERT GLYPH_BRANCH "a1.txt\n"
            GLYPH_VERT GLYPH_LAST "sub\n"
            GLYPH_VERT GLYPH_SPACE GLYPH_LAST "deep.txt\n"
            GLYPH_BRANCH "beta.txt\n"
            GLYPH_LAST "omega\n"
            GLYPH_SPACE GLYPH_LAST "z1.txt\n"
            "\n3 directories, 4 files\n",
            root);
        CHECK_STR_EQ(out, expected);
        free(expected);
    }
    free(out);
    free(err);

    /* Same tree with TREE_COLOR_ALWAYS: root and subdirectories colored blue. */
    opts.color_mode = TREE_COLOR_ALWAYS;
    rc = run_walk_capture(root, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");

    expected = (char *)malloc(exp_cap + 128U);
    CHECK(expected != NULL);
    if (expected != NULL) {
        (void)snprintf(
            expected, exp_cap + 128U,
            ANSI_BLUE "%s" ANSI_RESET "\n"
            GLYPH_BRANCH ANSI_BLUE "alpha" ANSI_RESET "\n"
            GLYPH_VERT GLYPH_BRANCH "a1.txt\n"
            GLYPH_VERT GLYPH_LAST ANSI_BLUE "sub" ANSI_RESET "\n"
            GLYPH_VERT GLYPH_SPACE GLYPH_LAST "deep.txt\n"
            GLYPH_BRANCH "beta.txt\n"
            GLYPH_LAST ANSI_BLUE "omega" ANSI_RESET "\n"
            GLYPH_SPACE GLYPH_LAST "z1.txt\n"
            "\n3 directories, 4 files\n",
            root);
        CHECK_STR_EQ(out, expected);
        free(expected);
    }
    free(out);
    free(err);
    remove_tree_recursive(root);
    free(root);

    /* Singular/plural check: 1 directory, 1 file */
    char *one_one = make_temp_dir();
    mkdir_p_rel(one_one, "only_dir");
    write_file_rel(one_one, "only_file.txt", "");

    opts.color_mode = TREE_COLOR_NEVER;
    rc = run_walk_capture(one_one, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, 1U);
    CHECK_EQ_SIZE(stats.files, 1U);
    CHECK_STR_CONTAINS(out, "\n1 directory, 1 file\n");
    free(out);
    free(err);
    remove_tree_recursive(one_one);
    free(one_one);

    /* Plural check: 2 directories, 3 files */
    char *two_three = make_temp_dir();
    mkdir_p_rel(two_three, "d1");
    mkdir_p_rel(two_three, "d2");
    write_file_rel(two_three, "f1.txt", "");
    write_file_rel(two_three, "d1/f2.txt", "");
    write_file_rel(two_three, "d2/f3.txt", "");

    rc = run_walk_capture(two_three, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, 2U);
    CHECK_EQ_SIZE(stats.files, 3U);
    CHECK_STR_CONTAINS(out, "\n2 directories, 3 files\n");
    free(out);
    free(err);
    remove_tree_recursive(two_three);
    free(two_three);
}

static void test_special_filenames(void) {
    char *root = make_temp_dir();
    write_file_rel(root, "-weird", "dash");
    mkdir_p_rel(root, "-dashdir");
    write_file_rel(root, "-dashdir/inside.txt", "in");
    mkdir_p_rel(root, "dir with spaces");
    write_file_rel(root, "dir with spaces/hello world.txt", "sp");
    write_file_rel(root, "caf\xc3\xa9.txt", "utf8");
    mkdir_p_rel(root, "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e");
    write_file_rel(root, "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e/\xe3\x83\x95\xe3\x82\xa1\xe3\x82\xa4\xe3\x83\xab.txt", "jp");

    TreeOptions opts;
    tree_options_init(&opts);
    opts.sort_entries = true;
    opts.color_mode = TREE_COLOR_NEVER;

    TreeStats stats;
    char *out = NULL;
    char *err = NULL;
    int rc = run_walk_capture(root, &opts, &stats, &out, &err);

    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, 3U);
    CHECK_EQ_SIZE(stats.files, 5U);
    CHECK_STR_EQ(out,
                 "-dashdir\n"
                 "  inside.txt\n"
                 "-weird\n"
                 "caf\xc3\xa9.txt\n"
                 "dir with spaces\n"
                 "  hello world.txt\n"
                 "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\n"
                 "  \xe3\x83\x95\xe3\x82\xa1\xe3\x82\xa4\xe3\x83\xab.txt\n");
    free(out);
    free(err);

    /* Tree mode with colors on special filenames */
    opts.tree_mode = true;
    opts.color_mode = TREE_COLOR_ALWAYS;
    rc = run_walk_capture(root, &opts, &stats, &out, &err);

    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, 3U);
    CHECK_EQ_SIZE(stats.files, 5U);
    CHECK_STR_CONTAINS(out, GLYPH_BRANCH ANSI_BLUE "-dashdir" ANSI_RESET "\n");
    CHECK_STR_CONTAINS(out, GLYPH_BRANCH "-weird\n");
    CHECK_STR_CONTAINS(out, GLYPH_BRANCH "caf\xc3\xa9.txt\n");
    CHECK_STR_CONTAINS(out, GLYPH_BRANCH ANSI_BLUE "dir with spaces" ANSI_RESET "\n");
    CHECK_STR_CONTAINS(out, GLYPH_LAST ANSI_BLUE "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e" ANSI_RESET "\n");
    CHECK_STR_CONTAINS(out, "\n3 directories, 5 files\n");
    free(out);
    free(err);

    remove_tree_recursive(root);
    free(root);
}

static void test_failed_root_tree_mode_and_empty_path(void) {
    char *root = make_temp_dir();
    char *missing = path_join(root, "missing_tree_root");
    char *reg_file = path_join(root, "plain_file.txt");
    write_file_rel(root, "plain_file.txt", "data");

    TreeOptions opts;
    tree_options_init(&opts);
    opts.tree_mode = true;
    opts.color_mode = TREE_COLOR_NEVER;

    TreeStats stats;
    char *out = NULL;
    char *err = NULL;

    /* Missing path in --tree mode must emit NO root header and NO footer. */
    stats.directories = 10U;
    stats.files = 20U;
    int rc = run_walk_capture(missing, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 1);
    CHECK_STR_EQ(out, "");
    CHECK_STR_CONTAINS(err, missing);
    CHECK_EQ_SIZE(stats.directories, 0U);
    CHECK_EQ_SIZE(stats.files, 0U);
    free(out);
    free(err);

    /* Regular file as root in --tree mode must emit empty stdout. */
    stats.directories = 10U;
    stats.files = 20U;
    rc = run_walk_capture(reg_file, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 1);
    CHECK_STR_EQ(out, "");
    CHECK_STR_CONTAINS(err, reg_file);
    CHECK_EQ_SIZE(stats.directories, 0U);
    CHECK_EQ_SIZE(stats.files, 0U);
    free(out);
    free(err);

    /* Unreadable root directory (chmod 000) in default and --tree modes. */
    if (geteuid() != 0U) {
        char *locked_root = path_join(root, "locked_root");
        mkdir_p_rel(root, "locked_root");
        write_file_rel(root, "locked_root/inside.txt", "hidden");
        CHECK_EQ_INT(chmod(locked_root, (mode_t)0000), 0);

        opts.tree_mode = false;
        stats.directories = 5U;
        stats.files = 6U;
        rc = run_walk_capture(locked_root, &opts, &stats, &out, &err);
        CHECK_EQ_INT(rc, 1);
        CHECK_STR_EQ(out, "");
        CHECK_STR_CONTAINS(err, locked_root);
        CHECK_EQ_SIZE(stats.directories, 0U);
        CHECK_EQ_SIZE(stats.files, 0U);
        free(out);
        free(err);

        opts.tree_mode = true;
        stats.directories = 5U;
        stats.files = 6U;
        rc = run_walk_capture(locked_root, &opts, &stats, &out, &err);
        CHECK_EQ_INT(rc, 1);
        CHECK_STR_EQ(out, "");
        CHECK_STR_CONTAINS(err, locked_root);
        CHECK_EQ_SIZE(stats.directories, 0U);
        CHECK_EQ_SIZE(stats.files, 0U);
        free(out);
        free(err);

        CHECK_EQ_INT(chmod(locked_root, (mode_t)0700), 0);
        free(locked_root);
    }

    /* Empty string "" path in both default and --tree modes. */
    opts.tree_mode = false;
    stats.directories = 3U;
    stats.files = 4U;
    rc = run_walk_capture("", &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 1);
    CHECK_STR_EQ(out, "");
    CHECK(err[0] != '\0');
    CHECK_EQ_SIZE(stats.directories, 0U);
    CHECK_EQ_SIZE(stats.files, 0U);
    free(out);
    free(err);

    opts.tree_mode = true;
    stats.directories = 3U;
    stats.files = 4U;
    rc = run_walk_capture("", &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 1);
    CHECK_STR_EQ(out, "");
    CHECK(err[0] != '\0');
    CHECK_EQ_SIZE(stats.directories, 0U);
    CHECK_EQ_SIZE(stats.files, 0U);
    free(out);
    free(err);

    free(missing);
    free(reg_file);
    remove_tree_recursive(root);
    free(root);
}

static void test_symlink_root_paths(void) {
    char *root = make_temp_dir();
    mkdir_p_rel(root, "real_target/sub");
    write_file_rel(root, "real_target/a.txt", "a");
    write_file_rel(root, "real_target/sub/b.txt", "b");
    make_symlink_rel("sub", root, "real_target/interior_dir_link");
    make_symlink_rel("..", root, "real_target/interior_parent_loop");

    write_file_rel(root, "plain.txt", "file");
    make_symlink_rel("real_target", root, "dir_symlink_root");
    make_symlink_rel("plain.txt", root, "file_symlink_root");
    make_symlink_rel("no_such_target", root, "dangling_symlink_root");

    char *dir_link = path_join(root, "dir_symlink_root");
    char *file_link = path_join(root, "file_symlink_root");
    char *dangling_link = path_join(root, "dangling_symlink_root");

    TreeOptions opts;
    tree_options_init(&opts);
    opts.sort_entries = true;
    opts.color_mode = TREE_COLOR_ALWAYS;

    TreeStats stats;
    char *out = NULL;
    char *err = NULL;

    /* Symlink-to-dir as root is traversed, while interior symlinks are NOT followed. */
    int rc = run_walk_capture(dir_link, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, 1U);
    CHECK_EQ_SIZE(stats.files, 4U);
    CHECK_STR_EQ(out,
                 "a.txt\n"
                 "interior_dir_link\n"
                 "interior_parent_loop\n"
                 ANSI_BLUE "sub" ANSI_RESET "\n"
                 "  b.txt\n");
    free(out);
    free(err);

    /* Same symlink-to-dir root in --tree mode. */
    opts.tree_mode = true;
    rc = run_walk_capture(dir_link, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 0);
    CHECK_STR_EQ(err, "");
    CHECK_EQ_SIZE(stats.directories, 1U);
    CHECK_EQ_SIZE(stats.files, 4U);
    CHECK_STR_CONTAINS(out, ANSI_BLUE);
    CHECK_STR_CONTAINS(out, GLYPH_BRANCH "interior_dir_link\n");
    CHECK_STR_CONTAINS(out, GLYPH_BRANCH "interior_parent_loop\n");
    CHECK_STR_CONTAINS(out, GLYPH_LAST ANSI_BLUE "sub" ANSI_RESET "\n");
    CHECK_STR_CONTAINS(out, "\n1 directory, 4 files\n");
    free(out);
    free(err);

    /* Dangling symlink as root path in --tree mode -> exit 1, empty stdout. */
    opts.color_mode = TREE_COLOR_NEVER;
    stats.directories = 9U;
    stats.files = 9U;
    rc = run_walk_capture(dangling_link, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 1);
    CHECK_STR_EQ(out, "");
    CHECK_STR_CONTAINS(err, dangling_link);
    CHECK_EQ_SIZE(stats.directories, 0U);
    CHECK_EQ_SIZE(stats.files, 0U);
    free(out);
    free(err);

    /* Symlink-to-file as root path in --tree mode -> exit 1, empty stdout. */
    stats.directories = 9U;
    stats.files = 9U;
    rc = run_walk_capture(file_link, &opts, &stats, &out, &err);
    CHECK_EQ_INT(rc, 1);
    CHECK_STR_EQ(out, "");
    CHECK_STR_CONTAINS(err, file_link);
    CHECK_EQ_SIZE(stats.directories, 0U);
    CHECK_EQ_SIZE(stats.files, 0U);
    free(out);
    free(err);

    free(dir_link);
    free(file_link);
    free(dangling_link);
    remove_tree_recursive(root);
    free(root);
}

static void check_write_error_with_stream(const char *root,
                                          FILE *failing_out,
                                          bool tree_mode) {
    FILE *err_fp = tmpfile();
    CHECK(err_fp != NULL);
    if (err_fp == NULL) {
        return;
    }

    TreeOptions opts;
    tree_options_init(&opts);
    opts.tree_mode = tree_mode;
    opts.sort_entries = tree_mode;
    opts.color_mode = TREE_COLOR_NEVER;
    opts.out = failing_out;
    opts.err = err_fp;

    TreeStats stats;
    int rc = tree_walk(root, &opts, &stats);
    char *err = read_stream_all(err_fp);
    (void)fclose(err_fp);

    CHECK_EQ_INT(rc, 1);
    CHECK_STR_CONTAINS(err, "write error");
    free(err);
}

static void test_output_write_errors(void) {
    char *root = make_temp_dir();
    mkdir_p_rel(root, "sub");
    write_file_rel(root, "sub/small.txt", "ok");
    char *ro_path = path_join(root, "sub/small.txt");

    /* 1. Read-only stream (portable POSIX EBADF write failure) in streaming & tree modes. */
    FILE *ro_fp1 = fopen(ro_path, "rb");
    CHECK(ro_fp1 != NULL);
    if (ro_fp1 != NULL) {
        check_write_error_with_stream(root, ro_fp1, false);
        (void)fclose(ro_fp1);
    }

    FILE *ro_fp2 = fopen(ro_path, "rb");
    CHECK(ro_fp2 != NULL);
    if (ro_fp2 != NULL) {
        check_write_error_with_stream(root, ro_fp2, true);
        (void)fclose(ro_fp2);
    }

    /* 2. Buffered small output flushed to /dev/full (ENOSPC on fflush) when available. */
    FILE *full_fp1 = fopen("/dev/full", "wb");
    if (full_fp1 != NULL) {
        check_write_error_with_stream(root, full_fp1, false);
        (void)fclose(full_fp1);
    }

    FILE *full_fp2 = fopen("/dev/full", "wb");
    if (full_fp2 != NULL) {
        check_write_error_with_stream(root, full_fp2, true);
        (void)fclose(full_fp2);
    }

    free(ro_path);
    remove_tree_recursive(root);
    free(root);
}

typedef void (*TestFn)(void);

typedef struct TestCase {
    const char *name;
    TestFn fn;
} TestCase;

int main(void) {
    static const TestCase tests[] = {
        {"test_options_init", test_options_init},
        {"test_should_colorize", test_should_colorize},
        {"test_default_video_mode", test_default_video_mode},
        {"test_empty_directory", test_empty_directory},
        {"test_deep_nesting", test_deep_nesting},
        {"test_trailing_slashes", test_trailing_slashes},
        {"test_symlinks_and_loops", test_symlinks_and_loops},
        {"test_unreadable_subdirectory", test_unreadable_subdirectory},
        {"test_error_paths_and_null_args", test_error_paths_and_null_args},
        {"test_max_depth", test_max_depth},
        {"test_hide_hidden", test_hide_hidden},
        {"test_sort_entries_and_entry_list_growth", test_sort_entries_and_entry_list_growth},
        {"test_tree_mode_and_pluralization", test_tree_mode_and_pluralization},
        {"test_special_filenames", test_special_filenames},
        {"test_failed_root_tree_mode_and_empty_path", test_failed_root_tree_mode_and_empty_path},
        {"test_symlink_root_paths", test_symlink_root_paths},
        {"test_output_write_errors", test_output_write_errors},
    };

    const size_t count = sizeof(tests) / sizeof(tests[0]);

    for (size_t i = 0U; i < count; i++) {
        g_tests_run++;
        g_current_test_failed = false;
        tests[i].fn();
        if (g_current_test_failed) {
            g_tests_failed++;
            (void)fprintf(stderr, "[FAIL] %s\n", tests[i].name);
        } else {
            (void)printf("[PASS] %s\n", tests[i].name);
        }
    }

    (void)printf("\nSummary: %zu/%zu tests passed (%zu checks, %zu failed)\n",
                 g_tests_run - g_tests_failed, g_tests_run,
                 g_checks_run, g_checks_failed);

    return (g_tests_failed == 0U && g_checks_failed == 0U) ? EXIT_SUCCESS : EXIT_FAILURE;
}
