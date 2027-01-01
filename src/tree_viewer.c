#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif

#include "tree_viewer.h"

#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* ANSI color sequences matching Hayyoth's video (blue directories). */
#define TREE_ANSI_BLUE "\033[0;34m"
#define TREE_ANSI_RESET "\033[0m"

/* UTF-8 box-drawing prefixes for --tree mode (explicit bytes for locale portability). */
#define TREE_GLYPH_BRANCH "\xe2\x94\x9c\xe2\x94\x80\xe2\x94\x80 " /* "├── " */
#define TREE_GLYPH_LAST "\xe2\x94\x94\xe2\x94\x80\xe2\x94\x80 "   /* "└── " */
#define TREE_GLYPH_VERT "\xe2\x94\x82   "                         /* "│   " */
#define TREE_GLYPH_SPACE "    "                                   /* "    " */

typedef struct PrefixStack {
    bool *items;
    size_t len;
    size_t cap;
} PrefixStack;

typedef struct DirEntry {
    char *name;
    bool is_dir;
} DirEntry;

typedef struct EntryList {
    DirEntry *items;
    size_t len;
    size_t cap;
} EntryList;

typedef struct WalkContext {
    TreeOptions opts;
    FILE *out;
    FILE *err;
    bool colorize;
    int write_errno;
    TreeStats stats;
    PrefixStack prefix;
} WalkContext;

void tree_options_init(TreeOptions *options) {
    if (options == NULL) {
        return;
    }
    options->max_depth = 0U;
    options->hide_hidden = false;
    options->sort_entries = false;
    options->tree_mode = false;
    options->color_mode = TREE_COLOR_AUTO;
    options->out = stdout;
    options->err = stderr;
}

bool tree_should_colorize(TreeColorMode mode, FILE *stream) {
    if (mode == TREE_COLOR_ALWAYS) {
        return true;
    }
    if (mode == TREE_COLOR_NEVER) {
        return false;
    }
    if (mode != TREE_COLOR_AUTO || stream == NULL) {
        return false;
    }

    const char *no_color = getenv("NO_COLOR");
    if (no_color != NULL && no_color[0] != '\0') {
        return false;
    }

    int saved_errno = errno;
    int fd = fileno(stream);
    bool is_tty = (fd >= 0) && (isatty(fd) == 1);
    errno = saved_errno;
    return is_tty;
}

static void report_error(FILE *err_stream, const char *path, int errnum) {
    (void)fprintf(err_stream, "tree_directory_viewer: %s: %s\n", path, strerror(errnum));
}

static char *dup_string(const char *src) {
    size_t len = strlen(src);
    if (len == SIZE_MAX) {
        errno = ENOMEM;
        return NULL;
    }
    char *copy = (char *)malloc(len + 1U);
    if (copy == NULL) {
        return NULL;
    }
    memcpy(copy, src, len + 1U);
    return copy;
}

static char *join_path(const char *parent, const char *name) {
    size_t parent_len = strlen(parent);
    size_t name_len = strlen(name);

    /* Collapse redundant trailing slashes while preserving root "/". */
    while (parent_len > 1U && parent[parent_len - 1U] == '/') {
        parent_len--;
    }

    bool needs_sep = (parent_len > 0U && parent[parent_len - 1U] != '/');
    size_t sep_len = needs_sep ? 1U : 0U;

    if (parent_len > SIZE_MAX - sep_len ||
        parent_len + sep_len > SIZE_MAX - name_len ||
        parent_len + sep_len + name_len > SIZE_MAX - 1U) {
        errno = ENAMETOOLONG;
        return NULL;
    }

    size_t total_len = parent_len + sep_len + name_len + 1U;
    char *joined = (char *)malloc(total_len);
    if (joined == NULL) {
        return NULL;
    }

    if (parent_len > 0U) {
        memcpy(joined, parent, parent_len);
    }
    size_t pos = parent_len;
    if (needs_sep) {
        joined[pos++] = '/';
    }
    memcpy(joined + pos, name, name_len);
    joined[pos + name_len] = '\0';
    return joined;
}

static bool is_dot_or_dotdot(const char *name) {
    return (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')));
}

static bool should_skip_entry(const char *name, bool hide_hidden) {
    if (is_dot_or_dotdot(name)) {
        return true;
    }
    if (hide_hidden && name[0] == '.') {
        return true;
    }
    return false;
}

static bool can_descend(size_t depth, size_t max_depth) {
    if (depth == SIZE_MAX) {
        return false;
    }
    if (max_depth == 0U) {
        return true;
    }
    return depth < (max_depth - 1U);
}

static int classify_entry(const char *parent_path,
                          const struct dirent *dp,
                          bool *is_dir_out,
                          FILE *err_stream) {
    *is_dir_out = false;

#if defined(_DIRENT_HAVE_D_TYPE) || (defined(DT_DIR) && defined(DT_UNKNOWN))
    if (dp->d_type == DT_DIR) {
        *is_dir_out = true;
        return 0;
    }
    if (dp->d_type != DT_UNKNOWN) {
        /* Fast path: regular files, symlinks (DT_LNK), pipes, sockets, etc.
         * Symlinks are never followed into directories. */
        return 0;
    }
#endif

    /* Fallback to lstat() only when d_type == DT_UNKNOWN or unavailable. */
    char *full_path = join_path(parent_path, dp->d_name);
    if (full_path == NULL) {
        report_error(err_stream, parent_path, errno);
        return -1;
    }

    struct stat st;
    int rc = 0;
    if (lstat(full_path, &st) == 0) {
        *is_dir_out = S_ISDIR(st.st_mode) != 0;
    } else {
        report_error(err_stream, full_path, errno);
        rc = -1;
    }

    free(full_path);
    return rc;
}

static int write_indent(FILE *out, size_t depth) {
    static const char spaces[] = "                                "; /* 32 spaces */
    const size_t chunk = sizeof(spaces) - 1U;

    if (depth == 0U) {
        return 0;
    }
    if (depth > SIZE_MAX / 2U) {
        errno = EOVERFLOW;
        return -1;
    }

    size_t remaining = depth * 2U;
    while (remaining > 0U) {
        size_t n = (remaining < chunk) ? remaining : chunk;
        if (fwrite(spaces, 1U, n, out) != n) {
            return -1;
        }
        remaining -= n;
    }
    return 0;
}

static int print_entry_name(FILE *out, const char *name, bool is_dir, bool colorize) {
    errno = 0;
    if (is_dir && colorize) {
        return (fprintf(out, TREE_ANSI_BLUE "%s" TREE_ANSI_RESET "\n", name) < 0) ? -1 : 0;
    }
    return (fprintf(out, "%s\n", name) < 0) ? -1 : 0;
}

static int print_indented_entry(FILE *out,
                                const char *name,
                                bool is_dir,
                                size_t depth,
                                bool colorize) {
    errno = 0;
    if (write_indent(out, depth) != 0) {
        return -1;
    }
    return print_entry_name(out, name, is_dir, colorize);
}

static void prefix_stack_init(PrefixStack *stack) {
    stack->items = NULL;
    stack->len = 0U;
    stack->cap = 0U;
}

static void prefix_stack_free(PrefixStack *stack) {
    free(stack->items);
    stack->items = NULL;
    stack->len = 0U;
    stack->cap = 0U;
}

static int prefix_stack_push(PrefixStack *stack, bool has_more_siblings) {
    if (stack->len == stack->cap) {
        size_t new_cap = (stack->cap == 0U) ? 16U : 0U;
        if (stack->cap != 0U) {
            if (stack->cap > SIZE_MAX / 2U) {
                errno = ENOMEM;
                return -1;
            }
            new_cap = stack->cap * 2U;
        }
        if (new_cap > SIZE_MAX / sizeof(bool)) {
            errno = ENOMEM;
            return -1;
        }
        bool *grown = (bool *)realloc(stack->items, new_cap * sizeof(bool));
        if (grown == NULL) {
            return -1;
        }
        stack->items = grown;
        stack->cap = new_cap;
    }
    stack->items[stack->len++] = has_more_siblings;
    return 0;
}

static void prefix_stack_pop(PrefixStack *stack) {
    if (stack->len > 0U) {
        stack->len--;
    }
}

static int print_tree_entry(FILE *out,
                            const PrefixStack *prefix,
                            bool is_last,
                            const char *name,
                            bool is_dir,
                            bool colorize) {
    errno = 0;
    for (size_t i = 0U; i < prefix->len; i++) {
        const char *seg = prefix->items[i] ? TREE_GLYPH_VERT : TREE_GLYPH_SPACE;
        if (fputs(seg, out) == EOF) {
            return -1;
        }
    }
    const char *connector = is_last ? TREE_GLYPH_LAST : TREE_GLYPH_BRANCH;
    if (fputs(connector, out) == EOF) {
        return -1;
    }
    return print_entry_name(out, name, is_dir, colorize);
}

static void entry_list_init(EntryList *list) {
    list->items = NULL;
    list->len = 0U;
    list->cap = 0U;
}

static void entry_list_free(EntryList *list) {
    for (size_t i = 0U; i < list->len; i++) {
        free(list->items[i].name);
    }
    free(list->items);
    list->items = NULL;
    list->len = 0U;
    list->cap = 0U;
}

static int entry_list_push(EntryList *list, const char *name, bool is_dir) {
    if (list->len == list->cap) {
        size_t new_cap = (list->cap == 0U) ? 16U : 0U;
        if (list->cap != 0U) {
            if (list->cap > SIZE_MAX / 2U) {
                errno = ENOMEM;
                return -1;
            }
            new_cap = list->cap * 2U;
        }
        if (new_cap > SIZE_MAX / sizeof(DirEntry)) {
            errno = ENOMEM;
            return -1;
        }
        DirEntry *grown = (DirEntry *)realloc(list->items, new_cap * sizeof(DirEntry));
        if (grown == NULL) {
            return -1;
        }
        list->items = grown;
        list->cap = new_cap;
    }

    char *copy = dup_string(name);
    if (copy == NULL) {
        return -1;
    }

    list->items[list->len].name = copy;
    list->items[list->len].is_dir = is_dir;
    list->len++;
    return 0;
}

static int compare_dir_entries(const void *lhs, const void *rhs) {
    const DirEntry *a = (const DirEntry *)lhs;
    const DirEntry *b = (const DirEntry *)rhs;
    return strcmp(a->name, b->name);
}

static void record_write_error(WalkContext *ctx) {
    if (ctx->write_errno == 0) {
        ctx->write_errno = (errno != 0) ? errno : EIO;
    }
}

/*
 * Streaming traversal used in default mode (!sort_entries && !tree_mode).
 * Prints entries inline in readdir() order with O(depth) memory.
 * Takes ownership of @p open_dir when non-NULL and always closes it.
 */
static int walk_stream(const char *path, DIR *open_dir, size_t depth, WalkContext *ctx) {
    DIR *dir = (open_dir != NULL) ? open_dir : opendir(path);
    if (dir == NULL) {
        report_error(ctx->err, path, errno);
        return 1;
    }

    int status = 0;

    for (;;) {
        errno = 0;
        const struct dirent *dp = readdir(dir);
        if (dp == NULL) {
            if (errno != 0) {
                report_error(ctx->err, path, errno);
                status = 1;
            }
            break;
        }

        if (should_skip_entry(dp->d_name, ctx->opts.hide_hidden)) {
            continue;
        }

        bool is_dir = false;
        if (classify_entry(path, dp, &is_dir, ctx->err) != 0) {
            status = 1;
        }

        if (print_indented_entry(ctx->out, dp->d_name, is_dir, depth, ctx->colorize) != 0) {
            record_write_error(ctx);
            status = 1;
        }

        if (is_dir) {
            ctx->stats.directories++;
            if (can_descend(depth, ctx->opts.max_depth)) {
                char *sub_path = join_path(path, dp->d_name);
                if (sub_path == NULL) {
                    report_error(ctx->err, path, errno);
                    status = 1;
                } else {
                    if (walk_stream(sub_path, NULL, depth + 1U, ctx) != 0) {
                        status = 1;
                    }
                    free(sub_path);
                }
            }
        } else {
            ctx->stats.files++;
        }
    }

    if (closedir(dir) != 0) {
        report_error(ctx->err, path, errno);
        status = 1;
    }

    return status;
}

/*
 * Buffered traversal used when sort_entries or tree_mode is enabled.
 * Collects all entries, closes DIR * BEFORE recursing (keeping O(1) open FDs),
 * optionally sorts with qsort(), then prints and descends.
 * Takes ownership of @p open_dir when non-NULL and always closes it.
 */
static int walk_buffered(const char *path, DIR *open_dir, size_t depth, WalkContext *ctx) {
    DIR *dir = (open_dir != NULL) ? open_dir : opendir(path);
    if (dir == NULL) {
        report_error(ctx->err, path, errno);
        return 1;
    }

    int status = 0;
    EntryList entries;
    entry_list_init(&entries);

    for (;;) {
        errno = 0;
        const struct dirent *dp = readdir(dir);
        if (dp == NULL) {
            if (errno != 0) {
                report_error(ctx->err, path, errno);
                status = 1;
            }
            break;
        }

        if (should_skip_entry(dp->d_name, ctx->opts.hide_hidden)) {
            continue;
        }

        bool is_dir = false;
        if (classify_entry(path, dp, &is_dir, ctx->err) != 0) {
            status = 1;
        }

        if (entry_list_push(&entries, dp->d_name, is_dir) != 0) {
            report_error(ctx->err, path, errno);
            status = 1;
            break;
        }
    }

    if (closedir(dir) != 0) {
        report_error(ctx->err, path, errno);
        status = 1;
    }

    if (ctx->opts.sort_entries && entries.len > 1U) {
        qsort(entries.items, entries.len, sizeof(DirEntry), compare_dir_entries);
    }

    for (size_t i = 0U; i < entries.len; i++) {
        const DirEntry *entry = &entries.items[i];
        bool is_last = (i + 1U == entries.len);

        int print_rc = 0;
        if (ctx->opts.tree_mode) {
            print_rc = print_tree_entry(ctx->out, &ctx->prefix, is_last,
                                        entry->name, entry->is_dir, ctx->colorize);
        } else {
            print_rc = print_indented_entry(ctx->out, entry->name, entry->is_dir,
                                            depth, ctx->colorize);
        }
        if (print_rc != 0) {
            record_write_error(ctx);
            status = 1;
        }

        if (entry->is_dir) {
            ctx->stats.directories++;
            if (can_descend(depth, ctx->opts.max_depth)) {
                char *sub_path = join_path(path, entry->name);
                if (sub_path == NULL) {
                    report_error(ctx->err, path, errno);
                    status = 1;
                } else {
                    bool pushed = false;
                    if (ctx->opts.tree_mode) {
                        if (prefix_stack_push(&ctx->prefix, !is_last) != 0) {
                            report_error(ctx->err, sub_path, errno);
                            status = 1;
                            free(sub_path);
                            continue;
                        }
                        pushed = true;
                    }

                    if (walk_buffered(sub_path, NULL, depth + 1U, ctx) != 0) {
                        status = 1;
                    }

                    if (pushed) {
                        prefix_stack_pop(&ctx->prefix);
                    }
                    free(sub_path);
                }
            }
        } else {
            ctx->stats.files++;
        }
    }

    entry_list_free(&entries);
    return status;
}

int tree_walk(const char *path, const TreeOptions *options, TreeStats *stats) {
    TreeOptions opts;
    if (options != NULL) {
        opts = *options;
    } else {
        tree_options_init(&opts);
    }

    FILE *out = (opts.out != NULL) ? opts.out : stdout;
    FILE *err = (opts.err != NULL) ? opts.err : stderr;

    if (stats != NULL) {
        stats->directories = 0U;
        stats->files = 0U;
    }

    if (path == NULL) {
        report_error(err, "(null)", EINVAL);
        return 1;
    }

    DIR *root_dir = opendir(path);
    if (root_dir == NULL) {
        report_error(err, path, errno);
        return 1;
    }

    WalkContext ctx;
    ctx.opts = opts;
    ctx.out = out;
    ctx.err = err;
    ctx.colorize = tree_should_colorize(opts.color_mode, out);
    ctx.write_errno = 0;
    ctx.stats.directories = 0U;
    ctx.stats.files = 0U;
    prefix_stack_init(&ctx.prefix);

    int status = 0;

    if (opts.tree_mode) {
        if (print_entry_name(ctx.out, path, true, ctx.colorize) != 0) {
            record_write_error(&ctx);
            status = 1;
        }
        if (walk_buffered(path, root_dir, 0U, &ctx) != 0) {
            status = 1;
        }
        errno = 0;
        if (fprintf(ctx.out, "\n%zu director%s, %zu file%s\n",
                    ctx.stats.directories,
                    (ctx.stats.directories == 1U) ? "y" : "ies",
                    ctx.stats.files,
                    (ctx.stats.files == 1U) ? "" : "s") < 0) {
            record_write_error(&ctx);
            status = 1;
        }
    } else if (opts.sort_entries) {
        status = walk_buffered(path, root_dir, 0U, &ctx);
    } else {
        status = walk_stream(path, root_dir, 0U, &ctx);
    }

    prefix_stack_free(&ctx.prefix);

    errno = 0;
    bool flush_failed = (fflush(ctx.out) != 0);
    int flush_errno = flush_failed ? errno : 0;
    if (flush_failed || ferror(ctx.out) != 0 || ctx.write_errno != 0) {
        int write_err = (ctx.write_errno != 0) ? ctx.write_errno
                                               : ((flush_errno != 0) ? flush_errno : EIO);
        report_error(ctx.err, "write error", write_err);
        status = 1;
    }

    if (stats != NULL) {
        *stats = ctx.stats;
    }

    return status;
}
