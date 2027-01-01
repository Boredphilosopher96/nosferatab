/* Strings are UTF-8 with a length and no zero inside. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#define NT_GUARD_KEY_LEN 32

enum {
  NT_GUARD_OK = 0,
  /* There is no key yet, or the person gave nothing. */
  NT_GUARD_NONE = 1,
  /* The person or the system said no. */
  NT_GUARD_DENIED = 2,
  /* The file can be read by others, or is no key. */
  NT_GUARD_UNSAFE = 3,
  /* This system has no such thing. */
  NT_GUARD_UNSUPPORTED = 4,
  NT_GUARD_FAILED = 5,
};

/* The 32 bytes that everything on disk is sealed with. `create` makes them if there are none. */
int32_t nt_guard_key_file(const uint8_t *path, size_t path_len, int32_t create, uint8_t *out, size_t out_len);
/* The same in the login Keychain, as a generic password that only this program may read unasked. */
int32_t nt_guard_key_keychain(const uint8_t *account, size_t account_len, int32_t create, uint8_t *out, size_t out_len);

/* Makes a folder that only its owner can open, or checks that it is one. */
int32_t nt_guard_private_dir(const uint8_t *path, size_t path_len);
/* Reads a file that only we can have written: a plain one with a single name, ours, 0600, in a folder that is
 * ours and 0700, without following links. NT_GUARD_UNSAFE for any other. */
/* The same without a copy: the open file and its size, and in `out` how it begins. */
int32_t nt_guard_open_own(const uint8_t *folder, size_t folder_len, const uint8_t *name, size_t name_len, uint8_t *out, size_t out_len, int32_t *fd, uint64_t *len);
int32_t nt_guard_read_own(const uint8_t *folder, size_t folder_len, const uint8_t *name, size_t name_len, uint8_t *out, size_t out_len, uint64_t *len);
/* Writes such a file at once, over any that has the name. The folder must be there. */
int32_t nt_guard_write_own(const uint8_t *folder, size_t folder_len, const uint8_t *name, size_t name_len, const uint8_t *data, size_t len);
/* Makes a new file for notes in such a folder and locks it for as long as this process has it. The sandbox closes the folder
 * and not the file. Returns it open for writing at its end, or -1. */
int32_t nt_guard_note_open(const uint8_t *folder, size_t folder_len);
int32_t nt_guard_note_write(int32_t fd, const uint8_t *data, size_t len);
/* Reads the notes of a process that ended and removes them. With `is_look` only the size, and empty ones are removed.
 * NT_GUARD_DENIED while the process lives. */
int32_t nt_guard_note_take(const uint8_t *folder, size_t folder_len, const uint8_t *name, size_t name_len, int32_t is_look, uint8_t *out, size_t out_len, uint64_t *len);
/* The folder that the system gives each user for what can be made again. */
int32_t nt_guard_cache_home(uint8_t *out, size_t out_len, uint64_t *len);

/* Asks on the terminal itself, not on standard input, and shows nothing of what is typed. Writes the
 * number of bytes to `len`. */
int32_t nt_guard_prompt(const uint8_t *text, size_t text_len, uint8_t *out, size_t out_len, uint64_t *len);

/* Starts this same program with other arguments, each ended by a zero. It gets one end of a socket as
 * descriptor 3 and nothing else that is open here, besides standard error. Returns the other end, or -1. */
int32_t nt_guard_pair(int32_t *a, int32_t *b);
int32_t nt_guard_start(const uint8_t *args, size_t args_len, int32_t *pid);
/* The same for one that goes on alone: no socket, no standard error, a session of its own. 0 when it started. */
int32_t nt_guard_start_apart(const uint8_t *args, size_t args_len);
/* This process only works when no other wants to. */
void nt_guard_yield(void);
/* Goes on as another program, with arguments that each end in a zero and every descriptor that is open here.
 * Comes back only if that fails. */
void nt_guard_become(const uint8_t *program, size_t program_len, const uint8_t *args, size_t args_len);
/* Waits for a process of nt_guard_start whose socket is closed. */
void nt_guard_reap(int32_t pid);

/* Sends as much as fits without waiting, or all of it with `wait`. Returns the number of bytes, or -1 when
 * the other side is gone. */
int64_t nt_guard_send(int32_t fd, const uint8_t *data, size_t len, int32_t wait);
/* Takes what is there. Returns 0 when that is nothing yet, and -1 when the other side is gone. */
int64_t nt_guard_receive(int32_t fd, uint8_t *out, size_t out_len);
void nt_guard_close(int32_t fd);
/* Waits until `a` or `b` can be read, or `a` written if `to_write`, or the time is over. Below 0 there is
 * no `b`, and no end to the time. */
void nt_guard_wait(int32_t a, int32_t b, int32_t to_write, int64_t timeout_ms);
/* A descriptor that is readable while `a` or `b` is, or -1. */
int32_t nt_guard_either(int32_t a, int32_t b);

/* Keeps debuggers away, and memory out of crash files. Can't be undone. */
void nt_guard_harden(void);

/* Whether the system keeps foreign libraries and debuggers out of this program, which on macOS depends on
 * how it was signed. An exception for anything but V8's compiler makes it no. */
int32_t nt_guard_is_hardened(void);

/* What to begin before the sandbox of a process with pages, and to wait for before its doors close. On Linux these read the
 * list of fonts, which is hundreds of files that each would cost a question to the porter. */
void nt_guard_use_early(void (*begin)(void), void (*wait)(void));
/* Translates a policy in the language of sandbox-exec, on a thread of its own because that takes
 * milliseconds. One at a time. On Linux it only starts the porter of nt_wall.h. */
int32_t nt_guard_translate(const uint8_t *policy, size_t policy_len);
/* Waits for the translation. The bytes hold for this build of the system only. */
int32_t nt_guard_translated(uint8_t *out, size_t out_len, uint64_t *len);
/* Enters the sandbox with a translated policy, for good. On Linux the policy is the rules of nt_wall.h. */
int32_t nt_guard_enter(const uint8_t *translated, size_t len);
/* A token that opens a file or folder to the rules for `class`, for whoever uses it inside the sandbox. */
int32_t nt_guard_grant(const uint8_t *class, size_t class_len, const uint8_t *path, size_t path_len, uint8_t *out, size_t out_len, uint64_t *len);
int32_t nt_guard_use_grant(const uint8_t *token, size_t token_len);
/* Names the build of the system, such as 24F74. */
int32_t nt_guard_system_build(uint8_t *out, size_t out_len, uint64_t *len);
/* Asks the sandbox of this process, without trying: 0 looks up a system service, 1 reads and 2 writes a
 * file, 3 starts a program, and 4 is whether there is any sandbox. */
/* Tries to connect, and says whether the system forbids it. */
int32_t nt_guard_has_no_network(void);
int32_t nt_guard_is_denied(int32_t what, const uint8_t *name, size_t name_len);
/* Where a file really is, without links. */
int32_t nt_guard_real_path(const uint8_t *path, size_t path_len, uint8_t *out, size_t out_len, uint64_t *len);
/* Asks the person at this machine for a fingerprint or their password, beside the text "nosferatab is trying
 * to REASON". Returns at once, and nt_guard_ask_answer has the answer. One question at a time. */
int32_t nt_guard_ask(const uint8_t *reason, size_t reason_len);
/* 0 while the person thinks, 1 for yes, 2 for no, 3 if nobody could be asked. */
int32_t nt_guard_ask_answer(void);
/* Takes the question away. */
void nt_guard_ask_stop(void);
/* Overwrites memory in a way that a compiler can't leave out. */
void nt_guard_wipe(uint8_t *data, size_t len);
