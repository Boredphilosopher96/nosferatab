/* The sandbox on Linux: a filter on system calls for every thread of this process, and a second process, the porter, that
 * opens files for it. macOS has a sandbox of its own that does both. */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* Starts the porter. Comes before anything that reads a page. Returns 0, or -1. */
int nt_wall_start(void);
/* Waits until the porter can read paths in this process, which has to be before it is hardened. */
void nt_wall_wait(void);
/* Closes the doors for good. `rules` is one rule a line: a letter, a space, and for most a real path.
 *   R  a folder or file and all below may be read
 *   W  the same, and written
 *   P  a folder for pictures, downloads and data;  D  one for downloads;  O  one for the files of `capture`
 *   X  closed, whatever the other rules say
 *   M  this process goes on where there is no sandbox, and only says so
 *   N  connections;  L  taking connections from this machine
 * Returns 0, or -1 with the doors open and the reason in `why`. */
int nt_wall_enter(const char *rules, size_t len, const char **why);
int nt_wall_is_entered(void);
