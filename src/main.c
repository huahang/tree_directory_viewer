#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "tree_viewer.h"

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int flush_stream_or_report(FILE *out, bool write_failed, int saved_errno) {
    int flush_err = 0;
    errno = 0;
    if (fflush(out) != 0) {
        flush_err = (errno != 0) ? errno : EIO;
    }
    if (write_failed || flush_err != 0 || ferror(out) != 0) {
        int errnum = (saved_errno != 0) ? saved_errno : ((flush_err != 0) ? flush_err : EIO);
        (void)fprintf(stderr, "tree_directory_viewer: write error: %s\n", strerror(errnum));
        return 1;
    }
    return 0;
}

static int print_usage(FILE *out) {
    errno = 0;
    bool write_failed = (fputs(
        "Usage: tree_directory_viewer [OPTIONS] [PATH]\n"
        "\n"
        "Display directory contents recursively (defaults to '.').\n"
        "\n"
        "Options:\n"
        "  -h, --help                   Show this help message and exit\n"
        "  -V, --version                Print version information and exit\n"
        "  -L, --level <depth>          Limit maximum recursion depth (integer >= 1)\n"
        "  -H, --no-hidden              Skip hidden entries (dotfiles)\n"
        "  -s, --sort                   Sort directory entries lexicographically\n"
        "  -t, --tree                   Render tree view with box-drawing connectors and summary\n"
        "      --color=<mode>           Colorize directories: auto, always, never (default: auto)\n"
        "      --no-color               Disable ANSI colors (alias for --color=never)\n"
        "  --                           Stop option parsing\n"
        "\n"
        "Exit codes:\n"
        "  0  Success\n"
        "  1  Filesystem or runtime error\n"
        "  2  Invalid command-line usage\n",
        out) == EOF);
    int saved_errno = write_failed ? errno : 0;
    return flush_stream_or_report(out, write_failed, saved_errno);
}

static int print_version(FILE *out) {
    errno = 0;
    bool write_failed = (fprintf(out, "tree_directory_viewer %s\n", TREE_VIEWER_VERSION) < 0);
    int saved_errno = write_failed ? errno : 0;
    return flush_stream_or_report(out, write_failed, saved_errno);
}

static bool parse_positive_depth(const char *arg, size_t *depth_out) {
    if (arg == NULL || arg[0] < '0' || arg[0] > '9') {
        return false;
    }

    errno = 0;
    char *end = NULL;
    unsigned long long parsed = strtoull(arg, &end, 10);
    if (errno == ERANGE || end == arg || *end != '\0') {
        return false;
    }
    if (parsed == 0ULL || parsed > (unsigned long long)SIZE_MAX) {
        return false;
    }

    *depth_out = (size_t)parsed;
    return true;
}

static bool parse_color_mode(const char *arg, TreeColorMode *mode_out) {
    if (arg == NULL) {
        return false;
    }
    if (strcmp(arg, "auto") == 0) {
        *mode_out = TREE_COLOR_AUTO;
        return true;
    }
    if (strcmp(arg, "always") == 0) {
        *mode_out = TREE_COLOR_ALWAYS;
        return true;
    }
    if (strcmp(arg, "never") == 0) {
        *mode_out = TREE_COLOR_NEVER;
        return true;
    }
    return false;
}

int main(int argc, char **argv) {
    TreeOptions opts;
    tree_options_init(&opts);

    const char *path = NULL;
    bool end_of_options = false;

    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];

        if (!end_of_options && strcmp(arg, "--") == 0) {
            end_of_options = true;
            continue;
        }

        if (!end_of_options && arg[0] == '-' && arg[1] == '-') {
            if (strcmp(arg, "--help") == 0) {
                return print_usage(stdout);
            }
            if (strcmp(arg, "--version") == 0) {
                return print_version(stdout);
            }
            if (strcmp(arg, "--no-hidden") == 0) {
                opts.hide_hidden = true;
                continue;
            }
            if (strcmp(arg, "--sort") == 0) {
                opts.sort_entries = true;
                continue;
            }
            if (strcmp(arg, "--tree") == 0) {
                opts.tree_mode = true;
                continue;
            }
            if (strcmp(arg, "--no-color") == 0) {
                opts.color_mode = TREE_COLOR_NEVER;
                continue;
            }
            if (strcmp(arg, "--level") == 0) {
                if (i + 1 >= argc) {
                    (void)fprintf(stderr, "tree_directory_viewer: option '--level' requires an argument\n");
                    return 2;
                }
                const char *val = argv[++i];
                if (!parse_positive_depth(val, &opts.max_depth)) {
                    (void)fprintf(stderr, "tree_directory_viewer: invalid depth '%s' (must be an integer >= 1)\n", val);
                    return 2;
                }
                continue;
            }
            if (strncmp(arg, "--level=", 8U) == 0) {
                const char *val = arg + 8U;
                if (!parse_positive_depth(val, &opts.max_depth)) {
                    (void)fprintf(stderr, "tree_directory_viewer: invalid depth '%s' (must be an integer >= 1)\n", val);
                    return 2;
                }
                continue;
            }
            if (strcmp(arg, "--color") == 0) {
                if (i + 1 >= argc) {
                    (void)fprintf(stderr, "tree_directory_viewer: option '--color' requires an argument\n");
                    return 2;
                }
                const char *val = argv[++i];
                if (!parse_color_mode(val, &opts.color_mode)) {
                    (void)fprintf(stderr, "tree_directory_viewer: invalid color mode '%s' (expected auto, always, or never)\n", val);
                    return 2;
                }
                continue;
            }
            if (strncmp(arg, "--color=", 8U) == 0) {
                const char *val = arg + 8U;
                if (!parse_color_mode(val, &opts.color_mode)) {
                    (void)fprintf(stderr, "tree_directory_viewer: invalid color mode '%s' (expected auto, always, or never)\n", val);
                    return 2;
                }
                continue;
            }

            (void)fprintf(stderr, "tree_directory_viewer: unknown option '%s'\n", arg);
            (void)fprintf(stderr, "Try 'tree_directory_viewer --help' for more information.\n");
            return 2;
        }

        if (!end_of_options && arg[0] == '-' && arg[1] != '\0') {
            for (size_t j = 1U; arg[j] != '\0'; j++) {
                char opt = arg[j];
                switch (opt) {
                    case 'h':
                        return print_usage(stdout);
                    case 'V':
                        return print_version(stdout);
                    case 'H':
                        opts.hide_hidden = true;
                        break;
                    case 's':
                        opts.sort_entries = true;
                        break;
                    case 't':
                        opts.tree_mode = true;
                        break;
                    case 'L': {
                        const char *val = NULL;
                        if (arg[j + 1U] != '\0') {
                            val = arg + j + 1U;
                        } else if (i + 1 < argc) {
                            val = argv[++i];
                        } else {
                            (void)fprintf(stderr, "tree_directory_viewer: option '-L' requires an argument\n");
                            return 2;
                        }
                        if (!parse_positive_depth(val, &opts.max_depth)) {
                            (void)fprintf(stderr, "tree_directory_viewer: invalid depth '%s' (must be an integer >= 1)\n", val);
                            return 2;
                        }
                        /* Consumed the rest of this argv element (if attached) or next argv. */
                        j = strlen(arg) - 1U;
                        break;
                    }
                    default:
                        (void)fprintf(stderr, "tree_directory_viewer: unknown option '-%c'\n", opt);
                        (void)fprintf(stderr, "Try 'tree_directory_viewer --help' for more information.\n");
                        return 2;
                }
            }
            continue;
        }

        if (path != NULL) {
            (void)fprintf(stderr, "tree_directory_viewer: unexpected extra argument '%s'\n", arg);
            (void)fprintf(stderr, "Try 'tree_directory_viewer --help' for more information.\n");
            return 2;
        }
        path = arg;
    }

    if (path == NULL) {
        path = ".";
    }

    return tree_walk(path, &opts, NULL);
}
