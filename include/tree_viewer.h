#ifndef TREE_VIEWER_H
#define TREE_VIEWER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Semantic version of the tree_directory_viewer library and CLI. */
#define TREE_VIEWER_VERSION "1.0.0"

/**
 * Controls whether ANSI blue color codes are emitted for directory names.
 */
typedef enum TreeColorMode {
    TREE_COLOR_AUTO = 0,   /**< Colorize if output is a TTY and NO_COLOR is unset/empty. */
    TREE_COLOR_ALWAYS = 1, /**< Always emit ANSI color escape codes for directories. */
    TREE_COLOR_NEVER = 2   /**< Never emit ANSI color escape codes. */
} TreeColorMode;

/**
 * Configuration options for tree_walk().
 *
 * Initialize with tree_options_init() before modifying individual fields.
 */
typedef struct TreeOptions {
    size_t max_depth;         /**< 0 = unlimited; >= 1 limits recursion depth (1 = direct children). */
    bool hide_hidden;         /**< Skip hidden entries starting with '.' (besides '.' and '..'). */
    bool sort_entries;        /**< Sort entries within each directory lexicographically (strcmp). */
    bool tree_mode;           /**< Print root header, UTF-8 box-drawing connectors, and summary footer. */
    TreeColorMode color_mode; /**< ANSI color mode for directory entries. */
    FILE *out;                /**< Output stream (defaults to stdout when NULL). */
    FILE *err;                /**< Diagnostic stream (defaults to stderr when NULL). */
} TreeOptions;

/**
 * Counters populated by tree_walk() when a non-NULL TreeStats pointer is provided.
 */
typedef struct TreeStats {
    size_t directories; /**< Number of subdirectories visited (excluding the root path). */
    size_t files;       /**< Number of non-directory entries visited. */
} TreeStats;

/**
 * Initialize a TreeOptions struct with default settings matching the base
 * video behavior (unlimited depth, show dotfiles, raw readdir order, 2-space
 * indentation, auto color, stdout/stderr streams).
 *
 * Safe no-op if @p options is NULL.
 */
void tree_options_init(TreeOptions *options);

/**
 * Determine whether directory names should be colorized for @p mode and @p stream.
 *
 * - TREE_COLOR_ALWAYS always returns true.
 * - TREE_COLOR_NEVER always returns false.
 * - TREE_COLOR_AUTO returns true iff @p stream is non-NULL, refers to a TTY
 *   (via fileno + isatty), and the NO_COLOR environment variable is unset or empty.
 */
bool tree_should_colorize(TreeColorMode mode, FILE *stream);

/**
 * Recursively walk and display the directory at @p path.
 *
 * Uses POSIX opendir()/readdir()/closedir() and the d_type == DT_DIR fast path,
 * falling back to lstat() only when d_type == DT_UNKNOWN (or unavailable).
 * Symlinks are never followed into subdirectories.
 *
 * @param path    Directory path to traverse (must be non-NULL).
 * @param options Optional traversal configuration (defaults used when NULL).
 * @param stats   Optional output pointer for visited directory/file counts (zeroed on entry).
 * @return 0 on complete success, or 1 if any filesystem, memory, I/O, or argument error occurred.
 */
int tree_walk(const char *path, const TreeOptions *options, TreeStats *stats);

#ifdef __cplusplus
}
#endif

#endif /* TREE_VIEWER_H */
