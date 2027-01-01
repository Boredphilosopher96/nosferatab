#define _GNU_SOURCE
#include "nt_guard.h"

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#ifdef __APPLE__
#include <Security/Security.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <pthread.h>
#include <sys/event.h>
#include <sys/ptrace.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#else
#include <sys/epoll.h>
#include <sys/prctl.h>
#include <sys/random.h>

#include "nt_wall.h"
#endif

extern char **environ;

static char *text(const uint8_t *data, size_t len) {
  char *s = malloc(len + 1);
  if (!s) abort();
  if (len) memcpy(s, data, len);
  s[len] = 0;
  return s;
}

#ifdef __APPLE__
/* LocalAuthentication has only an Objective-C interface. It is loaded when somebody has to be asked, because
 * linking it would make every start slower. */
typedef void *(*class_fn)(const char *name);
typedef void *(*selector_fn)(const char *name);
/* `objc_msgSend` has no type of its own. It is called as the method is that gets the message. */
typedef void *(*plain_fn)(void *object, void *selector);
typedef long (*number_fn)(void *object, void *selector);
typedef void (*evaluate_fn)(void *object, void *selector, long policy, CFStringRef reason, void (^reply)(signed char ok, void *error));

enum { POLICY_DEVICE_OWNER = 2, LA_FAILED = -1, LA_USER_CANCEL = -2 };

static struct {
  void *context;
  /* Of its own, because the answer to a question that was taken away can still come. */
  _Atomic int *answer;
} asking;

static struct {
  class_fn class;
  selector_fn selector;
  plain_fn send;
  number_fn send_for_number;
  evaluate_fn send_evaluate;
} objc;
#endif

int32_t nt_guard_ask(const uint8_t *reason, size_t reason_len) {
#ifdef __APPLE__
  if (asking.context) return NT_GUARD_FAILED;
  if (!objc.send) {
    if (!dlopen("/System/Library/Frameworks/LocalAuthentication.framework/LocalAuthentication", RTLD_NOW)) return NT_GUARD_UNSUPPORTED;
    objc.class = (class_fn)dlsym(RTLD_DEFAULT, "objc_getClass");
    objc.selector = (selector_fn)dlsym(RTLD_DEFAULT, "sel_registerName");
    void *send = dlsym(RTLD_DEFAULT, "objc_msgSend");
    objc.send = (plain_fn)send;
    objc.send_for_number = (number_fn)send;
    objc.send_evaluate = (evaluate_fn)send;
    if (!objc.class || !objc.selector || !objc.send) return NT_GUARD_UNSUPPORTED;
  }
  void *class = objc.class("LAContext");
  void *context = class ? objc.send(class, objc.selector("new")) : NULL;
  CFStringRef words = CFStringCreateWithBytes(NULL, reason, (CFIndex)reason_len, kCFStringEncodingUTF8, false);
  _Atomic int *answer = calloc(1, sizeof *answer);
  if (!context || !words || !answer) return NT_GUARD_FAILED;
  asking.context = context;
  asking.answer = answer;
  void *code = objc.selector("code");
  objc.send_evaluate(context, objc.selector("evaluatePolicy:localizedReason:reply:"), POLICY_DEVICE_OWNER, words, ^(signed char ok, void *error) {
    long why = ok || !error ? 0 : objc.send_for_number(error, code);
    atomic_store(answer, ok ? 1 : why == LA_FAILED || why == LA_USER_CANCEL ? 2 : 3);
  });
  CFRelease(words);
  return NT_GUARD_OK;
#else
  (void)reason, (void)reason_len;
  return NT_GUARD_UNSUPPORTED;
#endif
}

int32_t nt_guard_ask_answer(void) {
#ifdef __APPLE__
  return asking.answer ? atomic_load(asking.answer) : 3;
#else
  return 3;
#endif
}

void nt_guard_ask_stop(void) {
#ifdef __APPLE__
  if (!asking.context) return;
  objc.send(asking.context, objc.selector("invalidate"));
  objc.send(asking.context, objc.selector("release"));
  /* The few bytes of the answer stay, since the block may still write there. */
  asking.context = NULL;
  asking.answer = NULL;
#endif
}

void nt_guard_wipe(uint8_t *data, size_t len) {
  volatile uint8_t *p = data;
  while (len--) *p++ = 0;
}

static int random_bytes(uint8_t *out, size_t len) {
#ifdef __APPLE__
  return SecRandomCopyBytes(kSecRandomDefault, len, out) == errSecSuccess;
#else
  size_t at = 0;
  while (at < len) {
    ssize_t n = getrandom(out + at, len - at, 0);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return 0;
    at += (size_t)n;
  }
  return 1;
#endif
}

static int read_key(const char *path, uint8_t *out) {
  int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (fd < 0) return errno == ENOENT ? NT_GUARD_NONE : errno == EACCES ? NT_GUARD_DENIED : NT_GUARD_FAILED;
  struct stat s;
  int result = NT_GUARD_UNSAFE;
  if (fstat(fd, &s) == 0 && S_ISREG(s.st_mode) && s.st_uid == geteuid() && !(s.st_mode & 077) && s.st_size == NT_GUARD_KEY_LEN) {
    ssize_t n;
    do n = read(fd, out, NT_GUARD_KEY_LEN);
    while (n < 0 && errno == EINTR);
    result = n == NT_GUARD_KEY_LEN ? NT_GUARD_OK : NT_GUARD_FAILED;
  }
  close(fd);
  return result;
}

int32_t nt_guard_key_file(const uint8_t *path_text, size_t path_len, int32_t create, uint8_t *out, size_t out_len) {
  if (out_len != NT_GUARD_KEY_LEN) return NT_GUARD_FAILED;
  char *path = text(path_text, path_len);
  int result = read_key(path, out);
  if (result == NT_GUARD_NONE && create) {
    /* Written beside its place and then linked there, so that nobody ever sees half a key, and of two
     * programs that make one at the same time the second takes the first one's. */
    char *draft = NULL;
    result = NT_GUARD_FAILED;
    uint8_t key[NT_GUARD_KEY_LEN];
    if (asprintf(&draft, "%s.%ld", path, (long)getpid()) < 0) abort();
    int fd = random_bytes(key, sizeof key) ? open(draft, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600) : -1;
    if (fd >= 0) {
      int good = write(fd, key, sizeof key) == (ssize_t)sizeof key && fsync(fd) == 0;
      good = close(fd) == 0 && good;
      if (good && (link(draft, path) == 0 || errno == EEXIST)) result = read_key(path, out);
      unlink(draft);
    }
    nt_guard_wipe(key, sizeof key);
    free(draft);
  }
  free(path);
  return result;
}

#ifdef __APPLE__
static int of_status(OSStatus s) {
  switch (s) {
    case errSecSuccess: return NT_GUARD_OK;
    case errSecItemNotFound: return NT_GUARD_NONE;
    case errSecUserCanceled:
    case errSecAuthFailed:
    case errSecInteractionNotAllowed: return NT_GUARD_DENIED;
    default: return NT_GUARD_FAILED;
  }
}

static CFMutableDictionaryRef keychain_item(CFStringRef account) {
  CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  if (!d) abort();
  CFDictionarySetValue(d, kSecClass, kSecClassGenericPassword);
  CFDictionarySetValue(d, kSecAttrService, CFSTR("nosferatab"));
  CFDictionarySetValue(d, kSecAttrAccount, account);
  return d;
}

static int keychain_read(CFStringRef account, uint8_t *out) {
  CFMutableDictionaryRef query = keychain_item(account);
  CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
  CFTypeRef found = NULL;
  int result = of_status(SecItemCopyMatching(query, &found));
  if (result == NT_GUARD_OK) {
    if (found && CFGetTypeID(found) == CFDataGetTypeID() && CFDataGetLength(found) == NT_GUARD_KEY_LEN)
      CFDataGetBytes(found, CFRangeMake(0, NT_GUARD_KEY_LEN), out);
    else
      result = NT_GUARD_UNSAFE;
  }
  if (found) CFRelease(found);
  CFRelease(query);
  return result;
}
#endif

int32_t nt_guard_key_keychain(const uint8_t *account_text, size_t account_len, int32_t create, uint8_t *out, size_t out_len) {
#ifdef __APPLE__
  if (out_len != NT_GUARD_KEY_LEN) return NT_GUARD_FAILED;
  CFStringRef account = CFStringCreateWithBytes(NULL, account_text, (CFIndex)account_len, kCFStringEncodingUTF8, false);
  if (!account) return NT_GUARD_FAILED;
  int result = keychain_read(account, out);
  if (result == NT_GUARD_NONE && create) {
    uint8_t key[NT_GUARD_KEY_LEN];
    result = NT_GUARD_FAILED;
    if (random_bytes(key, sizeof key)) {
      CFMutableDictionaryRef item = keychain_item(account);
      CFDataRef data = CFDataCreate(NULL, key, sizeof key);
      if (!data) abort();
      CFDictionarySetValue(item, kSecValueData, data);
      CFDictionarySetValue(item, kSecAttrLabel, CFSTR("nosferatab"));
      CFDictionarySetValue(item, kSecAttrDescription, CFSTR("key for stored sign-ins and profiles"));
      OSStatus s = SecItemAdd(item, NULL);
      /* Another program of ours can have been faster. */
      result = s == errSecSuccess || s == errSecDuplicateItem ? keychain_read(account, out) : of_status(s);
      CFRelease(data);
      CFRelease(item);
    }
    nt_guard_wipe(key, sizeof key);
  }
  CFRelease(account);
  return result;
#else
  (void)account_text, (void)account_len, (void)create, (void)out, (void)out_len;
  return NT_GUARD_UNSUPPORTED;
#endif
}

int32_t nt_guard_real_path(const uint8_t *path_text, size_t path_len, uint8_t *out, size_t out_len, uint64_t *len) {
  *len = 0;
  char *path = text(path_text, path_len), *real = realpath(path, NULL);
  free(path);
  if (!real) return NT_GUARD_NONE;
  size_t n = strlen(real);
  int result = n <= out_len ? NT_GUARD_OK : NT_GUARD_FAILED;
  if (result == NT_GUARD_OK) {
    memcpy(out, real, n);
    *len = n;
  }
  free(real);
  return result;
}

int32_t nt_guard_private_dir(const uint8_t *path_text, size_t path_len) {
  char *path = text(path_text, path_len);
  int result = NT_GUARD_FAILED;
  struct stat s;
  if (mkdir(path, 0700) == 0 || errno == EEXIST) {
    if (lstat(path, &s) == 0) result = S_ISDIR(s.st_mode) && s.st_uid == geteuid() && !(s.st_mode & 077) ? NT_GUARD_OK : NT_GUARD_UNSAFE;
  }
  free(path);
  return result;
}

static int write_all(int fd, const uint8_t *data, size_t len) {
  while (len) {
    ssize_t n = write(fd, data, len);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return 0;
    data += n;
    len -= (size_t)n;
  }
  return 1;
}

/* Opens a folder that exists and that only its owner can open. */
static int open_private(const char *path) {
  int fd = open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  struct stat s;
  if (fd >= 0 && (fstat(fd, &s) != 0 || s.st_uid != geteuid() || (s.st_mode & 0777) != 0700)) {
    close(fd);
    fd = -1;
  }
  return fd;
}

/* Reads up to `len` bytes, and says how many there were. */
static size_t read_all(int fd, uint8_t *out, size_t len) {
  size_t done = 0;
  ssize_t n = 1;
  while (done < len && ((n = read(fd, out + done, len - done)) > 0 || (n < 0 && errno == EINTR)))
    if (n > 0) done += (size_t)n;
  return done;
}

/* Opens a plain file with a single name and 0600, and nothing that is reached through a link. */
static int32_t open_own(const uint8_t *folder_text, size_t folder_len, const uint8_t *name_text, size_t name_len, int32_t *out, uint64_t *len) {
  char *folder = text(folder_text, folder_len), *name = text(name_text, name_len);
  int result = NT_GUARD_NONE, dir = open_private(folder);
  /* Without waiting, or a pipe with this name would hold up the start. */
  int fd = dir >= 0 ? openat(dir, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC) : -1;
  struct stat s;
  if (fd >= 0) {
    result = NT_GUARD_UNSAFE;
    if (fstat(fd, &s) == 0 && S_ISREG(s.st_mode) && s.st_uid == geteuid() && (s.st_mode & 07777) == 0600 && s.st_nlink == 1 && s.st_size >= 0) {
      *out = fd;
      *len = (uint64_t)s.st_size;
      result = NT_GUARD_OK;
    } else close(fd);
  }
  if (dir >= 0) close(dir);
  free(folder);
  free(name);
  return result;
}

int32_t nt_guard_read_own(const uint8_t *folder, size_t folder_len, const uint8_t *name, size_t name_len, uint8_t *out, size_t out_len, uint64_t *len) {
  *len = 0;
  int32_t fd;
  uint64_t size;
  int32_t result = open_own(folder, folder_len, name, name_len, &fd, &size);
  if (result != NT_GUARD_OK) return result;
  if (size <= out_len && read_all(fd, out, (size_t)size) == size) *len = size;
  else result = NT_GUARD_UNSAFE;
  close(fd);
  return result;
}

int32_t nt_guard_open_own(const uint8_t *folder, size_t folder_len, const uint8_t *name, size_t name_len, uint8_t *out, size_t out_len, int32_t *fd, uint64_t *len) {
  int32_t result = open_own(folder, folder_len, name, name_len, fd, len);
  if (result != NT_GUARD_OK) return result;
  size_t want = *len < out_len ? (size_t)*len : out_len;
  if (read_all(*fd, out, want) == want) return NT_GUARD_OK;
  close(*fd);
  return NT_GUARD_UNSAFE;
}

int32_t nt_guard_write_own(const uint8_t *folder_text, size_t folder_len, const uint8_t *name_text, size_t name_len, const uint8_t *data, size_t len) {
  char *folder = text(folder_text, folder_len), *name = text(name_text, name_len), *draft = NULL;
  int result = NT_GUARD_FAILED, dir = open_private(folder);
  /* As the sandbox lets drafts be called. Two threads can write the same file. */
  static _Atomic unsigned drafts;
  if (asprintf(&draft, "%s.blood-tmp-%ld-%u", name, (long)getpid(), atomic_fetch_add(&drafts, 1)) < 0) abort();
  if (dir >= 0) {
    /* One is left behind when a program of the same number was stopped here. */
    unlinkat(dir, draft, 0);
    int fd = openat(dir, draft, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd >= 0) {
      /* Only a umask can make it differ, and the sandbox on Linux refuses fchmod. */
      struct stat made;
      int good = fstat(fd, &made) == 0 && ((made.st_mode & 07777) == 0600 || fchmod(fd, 0600) == 0) && write_all(fd, data, len);
      good = close(fd) == 0 && good;
      if (good && renameat(dir, draft, dir, name) == 0) result = NT_GUARD_OK;
      else unlinkat(dir, draft, 0);
    }
    close(dir);
  }
  free(folder);
  free(name);
  free(draft);
  return result;
}

int32_t nt_guard_note_open(const uint8_t *folder_text, size_t folder_len) {
  char *folder = text(folder_text, folder_len), name[40];
  uint64_t id;
  int dir = open_private(folder), fd = -1;
  free(folder);
  if (dir < 0) return -1;
  if (random_bytes((uint8_t *)&id, sizeof id)) {
    snprintf(name, sizeof name, "%016llx.notes", (unsigned long long)id);
    fd = openat(dir, name, O_WRONLY | O_APPEND | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    struct stat made;
    if (fd >= 0 && (flock(fd, LOCK_EX | LOCK_NB) != 0 || fstat(fd, &made) != 0 || ((made.st_mode & 07777) != 0600 && fchmod(fd, 0600) != 0))) {
      unlinkat(dir, name, 0);
      close(fd);
      fd = -1;
    }
  }
  close(dir);
  return fd;
}

int32_t nt_guard_note_write(int32_t fd, const uint8_t *data, size_t len) { return write_all(fd, data, len); }

int32_t nt_guard_note_take(const uint8_t *folder_text, size_t folder_len, const uint8_t *name_text, size_t name_len, int32_t is_look, uint8_t *out, size_t out_len, uint64_t *len) {
  int32_t fd;
  *len = 0;
  int32_t result = open_own(folder_text, folder_len, name_text, name_len, &fd, len);
  if (result != NT_GUARD_OK) return result;
  struct stat now;
  if (flock(fd, LOCK_EX | LOCK_NB) != 0 || fstat(fd, &now) != 0) result = NT_GUARD_DENIED;
  else {
    *len = (uint64_t)now.st_size;
    if (!is_look || !*len) {
      if (*len > out_len || read_all(fd, out, (size_t)*len) != *len) result = NT_GUARD_UNSAFE;
      char *folder = text(folder_text, folder_len), *name = text(name_text, name_len);
      int dir = open_private(folder);
      if (dir < 0 || unlinkat(dir, name, 0) != 0) result = NT_GUARD_FAILED;
      if (dir >= 0) close(dir);
      free(folder);
      free(name);
    }
  }
  close(fd);
  return result;
}

int32_t nt_guard_cache_home(uint8_t *out, size_t out_len, uint64_t *len) {
  *len = 0;
#ifdef __APPLE__
  size_t n = confstr(_CS_DARWIN_USER_CACHE_DIR, (char *)out, out_len);
  if (n < 2 || n > out_len) return NT_GUARD_FAILED;
  *len = n - 1;
  return NT_GUARD_OK;
#else
  (void)out, (void)out_len;
  return NT_GUARD_UNSUPPORTED;
#endif
}

int32_t nt_guard_prompt(const uint8_t *prompt, size_t prompt_len, uint8_t *out, size_t out_len, uint64_t *len) {
  *len = 0;
  int fd = open("/dev/tty", O_RDWR | O_CLOEXEC | O_NOCTTY);
  if (fd < 0) return NT_GUARD_UNSUPPORTED;
  struct termios before, quiet;
  if (tcgetattr(fd, &before) != 0) {
    close(fd);
    return NT_GUARD_UNSUPPORTED;
  }
  /* Byte by byte and without signals, so that the terminal is always put back, also after Ctrl-C. */
  quiet = before;
  quiet.c_lflag &= ~(tcflag_t)(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
  quiet.c_iflag &= ~(tcflag_t)(INLCR | IGNCR);
  quiet.c_iflag |= ICRNL;
  quiet.c_cc[VMIN] = 1;
  quiet.c_cc[VTIME] = 0;
  int result = NT_GUARD_FAILED;
  if (tcsetattr(fd, TCSAFLUSH, &quiet) == 0 && write_all(fd, prompt, prompt_len)) {
    size_t n = 0;
    for (;;) {
      uint8_t c;
      ssize_t got = read(fd, &c, 1);
      if (got < 0 && errno == EINTR) continue;
      if (got <= 0 || c == 3 || c == 4 || c == 28) { result = NT_GUARD_DENIED; break; }
      if (c == '\n') { result = n ? NT_GUARD_OK : NT_GUARD_NONE; break; }
      if (c == 127 || c == 8) {
        /* A whole character, which can be several bytes. */
        while (n && (out[--n] & 0xc0) == 0x80) {}
      } else if (c == 21) n = 0;
      else if (n < out_len) out[n++] = c;
      else { result = NT_GUARD_FAILED; break; }
    }
    *len = result == NT_GUARD_OK ? n : 0;
    write_all(fd, (const uint8_t *)"\n", 1);
  }
  tcsetattr(fd, TCSAFLUSH, &before);
  close(fd);
  return result;
}

/* The path of this program's file. */
static char *own_path(void) {
#ifdef __APPLE__
  uint32_t size = 0;
  _NSGetExecutablePath(NULL, &size);
  char *path = malloc(size + 1);
  if (!path) abort();
  if (_NSGetExecutablePath(path, &size) != 0) {
    free(path);
    return NULL;
  }
  return path;
#else
  return strdup("/proc/self/exe");
#endif
}

/* Variables that make the system or the TLS library load other people's code into a program, or write down
 * the keys of its connections. */
static int is_harmful(const char *variable) {
  static const char *const starts[] = {"DYLD_", "LD_", "Malloc", "SSLKEYLOGFILE=", "OPENSSL_CONF=", "OPENSSL_ENGINES=", "OPENSSL_MODULES="};
  for (size_t i = 0; i < sizeof starts / sizeof *starts; i++)
    if (!strncmp(variable, starts[i], strlen(starts[i]))) return 1;
  return 0;
}

int32_t nt_guard_pair(int32_t *a, int32_t *b) {
  int ends[2];
  *a = *b = -1;
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, ends) != 0) return -1;
  for (int i = 0; i < 2; i++) {
    /* A started process gets its end as descriptor 3, so neither may be in the way there. */
    int up = fcntl(ends[i], F_DUPFD_CLOEXEC, 10);
    close(ends[i]);
    ends[i] = up;
    /* macOS heeds MSG_DONTWAIT when receiving but not when sending. This also holds for the end that a
     * started process gets, since both descriptors are of the same open socket. */
    if (up >= 0) fcntl(up, F_SETFL, fcntl(up, F_GETFL) | O_NONBLOCK);
#ifdef __APPLE__
    int on = 1;
    if (up >= 0) setsockopt(up, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
  }
  if (ends[0] < 0 || ends[1] < 0) {
    nt_guard_close(ends[0]);
    nt_guard_close(ends[1]);
    return -1;
  }
  *a = ends[0];
  *b = ends[1];
  return 0;
}

/* `apart` is for one that nobody waits for, with no socket and no standard error. */
static int32_t start(const uint8_t *args, size_t args_len, int apart, int32_t *pid) {
  int ends[2] = {-1, -1};
  *pid = 0;
  char *path = own_path();
  if (!path) return -1;
  if (!apart && nt_guard_pair(&ends[0], &ends[1]) != 0) {
    free(path);
    return -1;
  }
  size_t count = 0, vars = 0;
  for (size_t i = 0; i < args_len; i++) count += args[i] == 0;
  while (environ[vars]) vars++;
  char **argv = calloc(count + 2, sizeof *argv), **env = calloc(vars + 1, sizeof *env);
  char *copy = text(args, args_len);
  if (!argv || !env) abort();
  argv[0] = (char *)"nosferatab";
  const char *at = copy;
  for (size_t i = 0; i < count; i++) {
    argv[i + 1] = (char *)at;
    at += strlen(at) + 1;
  }
  for (size_t i = 0, k = 0; i < vars; i++) if (!is_harmful(environ[i])) env[k++] = environ[i];

  posix_spawn_file_actions_t files;
  posix_spawnattr_t attr;
  posix_spawn_file_actions_init(&files);
  posix_spawnattr_init(&attr);
  int bad = posix_spawn_file_actions_addopen(&files, 0, "/dev/null", O_RDONLY, 0);
  bad = bad || posix_spawn_file_actions_addopen(&files, 1, "/dev/null", O_WRONLY, 0);
  if (apart) bad = bad || posix_spawn_file_actions_addopen(&files, 2, "/dev/null", O_WRONLY, 0);
  else bad = bad || posix_spawn_file_actions_adddup2(&files, ends[1], 3);
  /* A group of its own, so that Ctrl-C in a terminal doesn't end it before the pages are closed. */
  short flags = (apart ? POSIX_SPAWN_SETSID : POSIX_SPAWN_SETPGROUP) | POSIX_SPAWN_SETSIGMASK;
  sigset_t none;
  sigemptyset(&none);
  posix_spawnattr_setsigmask(&attr, &none);
#ifdef __APPLE__
  flags |= POSIX_SPAWN_CLOEXEC_DEFAULT;
  if (!apart) bad = bad || posix_spawn_file_actions_addinherit_np(&files, 2);
#else
  bad = bad || posix_spawn_file_actions_addclosefrom_np(&files, apart ? 3 : 4);
#endif
  bad = bad || posix_spawnattr_setflags(&attr, flags);
  pid_t child = 0;
  bad = bad || posix_spawn(&child, path, &files, &attr, argv, env);
  posix_spawn_file_actions_destroy(&files);
  posix_spawnattr_destroy(&attr);
  free(argv);
  free(env);
  free(copy);
  free(path);
  if (apart) return bad ? -1 : 0;
  close(ends[1]);
  if (bad) {
    close(ends[0]);
    return -1;
  }
  *pid = child;
  return ends[0];
}
int32_t nt_guard_start(const uint8_t *args, size_t args_len, int32_t *pid) { return start(args, args_len, 0, pid); }
int32_t nt_guard_start_apart(const uint8_t *args, size_t args_len) {
  int32_t pid;
  return start(args, args_len, 1, &pid);
}
void nt_guard_yield(void) { (void)!nice(19); }

void nt_guard_become(const uint8_t *program, size_t program_len, const uint8_t *args, size_t args_len) {
  size_t count = 0;
  for (size_t i = 0; i < args_len; i++) count += args[i] == 0;
  char **argv = calloc(count + 2, sizeof *argv), *path = text(program, program_len), *copy = text(args, args_len);
  if (!argv) abort();
  argv[0] = path;
  const char *at = copy;
  for (size_t i = 0; i < count; i++) {
    argv[i + 1] = (char *)at;
    at += strlen(at) + 1;
  }
  /* Which names this program, or it would become itself without end. */
  unsetenv("NOSFERATAB_CHROMIUM");
  execv(path, argv);
  free(argv);
  free(path);
  free(copy);
}

void nt_guard_reap(int32_t pid) {
  if (pid <= 0) return;
  while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {}
}

#ifdef MSG_NOSIGNAL
#define QUIET MSG_NOSIGNAL
#else
#define QUIET 0 /* SO_NOSIGPIPE does it. */
#endif

int64_t nt_guard_send(int32_t fd, const uint8_t *data, size_t len, int32_t wait) {
  size_t at = 0;
  while (at < len) {
    ssize_t n = send(fd, data + at, len - at, MSG_DONTWAIT | QUIET);
    if (n > 0) at += (size_t)n;
    else if (n < 0 && errno == EINTR) continue;
    else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == ENOBUFS)) {
      if (!wait) break;
      struct pollfd p = {fd, POLLOUT, 0};
      poll(&p, 1, 1000);
    } else return -1;
  }
  return (int64_t)at;
}

int64_t nt_guard_receive(int32_t fd, uint8_t *out, size_t out_len) {
  for (;;) {
    ssize_t n = recv(fd, out, out_len, MSG_DONTWAIT);
    if (n > 0) return n;
    if (n < 0 && errno == EINTR) continue;
    return n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -1;
  }
}

void nt_guard_close(int32_t fd) {
  if (fd >= 0) close(fd);
}

void nt_guard_wait(int32_t a, int32_t b, int32_t to_write, int64_t timeout_ms) {
  /* Descriptors below 0 are skipped. */
  struct pollfd p[2] = {{a, (short)(POLLIN | (to_write ? POLLOUT : 0)), 0}, {b, POLLIN, 0}};
  poll(p, 2, timeout_ms < 0 ? -1 : timeout_ms > 60000 ? 60000 : (int)timeout_ms);
}

int32_t nt_guard_either(int32_t a, int32_t b) {
#ifdef __APPLE__
  int q = kqueue();
  if (q < 0) return -1;
  fcntl(q, F_SETFD, FD_CLOEXEC);
  struct kevent e[2];
  EV_SET(&e[0], a, EVFILT_READ, EV_ADD, 0, 0, NULL);
  EV_SET(&e[1], b, EVFILT_READ, EV_ADD, 0, 0, NULL);
  int good = kevent(q, e, 2, NULL, 0, NULL) == 0;
#else
  int q = epoll_create1(EPOLL_CLOEXEC);
  if (q < 0) return -1;
  struct epoll_event e = {.events = EPOLLIN};
  int good = epoll_ctl(q, EPOLL_CTL_ADD, a, &e) == 0 && epoll_ctl(q, EPOLL_CTL_ADD, b, &e) == 0;
#endif
  if (good) return q;
  close(q);
  return -1;
}

void nt_guard_harden(void) {
  struct rlimit none = {0, 0};
  setrlimit(RLIMIT_CORE, &none);
#ifdef __APPLE__
  ptrace(PT_DENY_ATTACH, 0, 0, 0);
#else
  nt_wall_wait();
  prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
#endif
}

#ifdef __APPLE__
/* Not in a public header, but the system's own tools and Chromium call it. The flags are in cs_blobs.h of
 * Apple's kernel sources. */
extern int csops(pid_t pid, unsigned int what, void *out, size_t out_len);
enum { CS_STATUS = 0, CS_ENTITLEMENTS = 7, CS_VALID_FLAG = 0x1, CS_DEBUGGABLE_FLAG = 0x4, CS_RUNTIME_FLAG = 0x10000 };

/* Whether the signature gives up nothing of the hardened runtime but what V8's compiler needs. The kernel
 * answers with 4 bytes of a name, 4 of the length, which counts all 8, and the property list, which codesign
 * ends with a zero that counts too. Without a list all 8 are zero. */
static int gives_up_only_jit(void) {
  static const char kKey[] = "<key>", kJit[] = "<key>com.apple.security.cs.allow-jit</key>";
  char *all = calloc(1, 1 << 16);
  if (!all) return 0;
  int is_good = csops(getpid(), CS_ENTITLEMENTS, all, (1 << 16) - 1) == 0;
  uint32_t len = (uint32_t)(uint8_t)all[4] << 24 | (uint32_t)(uint8_t)all[5] << 16 | (uint32_t)(uint8_t)all[6] << 8 | (uint8_t)all[7];
  if (is_good && len) {
    /* A list that the search below couldn't read counts as giving up everything. */
    size_t text = strlen(all + 8);
    is_good = len > 8 && len < 1 << 16 && (text == len - 8 || text == len - 9) && strstr(all + 8, "<plist");
    for (const char *p = all + 8; is_good && (p = strstr(p, kKey)); p += sizeof kKey - 1)
      is_good = !strncmp(p, kJit, sizeof kJit - 1);
  }
  free(all);
  return is_good;
}
#endif

int32_t nt_guard_is_hardened(void) {
#ifdef __APPLE__
  uint32_t flags = 0;
  if (csops(getpid(), CS_STATUS, &flags, sizeof flags) != 0) return 0;
  return (flags & CS_VALID_FLAG) && (flags & CS_RUNTIME_FLAG) && !(flags & CS_DEBUGGABLE_FLAG) && gives_up_only_jit();
#else
  return 0;
#endif
}

#ifdef __APPLE__
/* Parts of the system's library that no public header has, except for one that is marked as outdated. Apple
 * offers nothing in their place to command-line tools. Chromium enters its sandbox in the same way, in
 * sandbox/mac/seatbelt.cc. */
extern int sandbox_check(pid_t pid, const char *operation, int type, ...);
extern char *sandbox_extension_issue_file(const char *class, const char *path, uint32_t flags);
extern int64_t sandbox_extension_consume(const char *token);
enum { FILTER_NONE = 0, FILTER_PATH = 1, FILTER_GLOBAL_NAME = 2 };

struct profile {
  char *builtin;
  const uint8_t *data;
  size_t size;
};
typedef struct profile *(*compile_fn)(const char *policy, void *params, char **error);
typedef int (*apply_fn)(struct profile *profile);
typedef void (*release_fn)(struct profile *profile);

static void *sandbox_function(const char *name) {
  static void *lib;
  if (!lib) lib = dlopen("/usr/lib/libsandbox.1.dylib", RTLD_NOW | RTLD_LOCAL);
  return lib ? dlsym(lib, name) : NULL;
}

static struct {
  pthread_t thread;
  char *policy, *error;
  struct profile *profile;
  int begun;
} translation;

static void *translate(void *unused) {
  (void)unused;
  compile_fn compile = (compile_fn)sandbox_function("sandbox_compile_string");
  if (compile) translation.profile = compile(translation.policy, NULL, &translation.error);
  return NULL;
}
#endif

static struct { void (*begin)(void), (*wait)(void); int is_begun; } early;
void nt_guard_use_early(void (*begin)(void), void (*wait)(void)) {
  early.begin = begin;
  early.wait = wait;
}

int32_t nt_guard_translate(const uint8_t *policy, size_t policy_len) {
#ifdef __APPLE__
  if (translation.begun) return NT_GUARD_FAILED;
  memset(&translation, 0, sizeof translation);
  translation.policy = text(policy, policy_len);
  if (pthread_create(&translation.thread, NULL, translate, NULL) != 0) {
    free(translation.policy);
    return NT_GUARD_FAILED;
  }
  translation.begun = 1;
  return NT_GUARD_OK;
#else
  int bad = nt_wall_start();
  /* Only the rules of a process with pages have P. */
  if (early.begin && policy_len && memmem(policy, policy_len, "\nP ", 3)) {
    early.begin();
    early.is_begun = 1;
  }
  return bad ? NT_GUARD_FAILED : NT_GUARD_OK;
#endif
}

int32_t nt_guard_translated(uint8_t *out, size_t out_len, uint64_t *len) {
  *len = 0;
#ifdef __APPLE__
  if (!translation.begun) return NT_GUARD_FAILED;
  translation.begun = 0;
  pthread_join(translation.thread, NULL);
  free(translation.policy);
  if (translation.error) {
    fprintf(stderr, "nosferatab: sandbox: %s\n", translation.error);
    free(translation.error);
  }
  struct profile *p = translation.profile;
  if (!p) return NT_GUARD_FAILED;
  int result = p->size <= out_len ? NT_GUARD_OK : NT_GUARD_FAILED;
  if (result == NT_GUARD_OK) {
    memcpy(out, p->data, p->size);
    *len = p->size;
  }
  release_fn release = (release_fn)sandbox_function("sandbox_free_profile");
  if (release) release(p);
  return result;
#else
  (void)out, (void)out_len;
  return NT_GUARD_UNSUPPORTED;
#endif
}

int32_t nt_guard_enter(const uint8_t *translated, size_t len) {
#ifdef __APPLE__
  apply_fn apply = (apply_fn)sandbox_function("sandbox_apply");
  struct profile p = {NULL, translated, len};
  return apply && len && apply(&p) == 0 ? NT_GUARD_OK : NT_GUARD_FAILED;
#else
  const char *why;
  if (early.is_begun) early.wait();
  if (nt_wall_enter((const char *)translated, len, &why) == 0) return NT_GUARD_OK;
  int goes_on = !nt_wall_is_entered() && len > 1 && translated[0] == 'M';
  fprintf(stderr, "nosferatab: no sandbox, because %s%s\n", why, goes_on ? ". Open only pages that you trust" : "");
  return NT_GUARD_FAILED;
#endif
}

int32_t nt_guard_grant(const uint8_t *class_text, size_t class_len, const uint8_t *path_text, size_t path_len, uint8_t *out, size_t out_len, uint64_t *len) {
  *len = 0;
#ifdef __APPLE__
  char *class = text(class_text, class_len), *path = text(path_text, path_len);
  char *token = sandbox_extension_issue_file(class, path, 0);
  free(class);
  free(path);
  if (!token) return NT_GUARD_FAILED;
  size_t n = strlen(token);
  int result = n <= out_len ? NT_GUARD_OK : NT_GUARD_FAILED;
  if (result == NT_GUARD_OK) {
    memcpy(out, token, n);
    *len = n;
  }
  free(token);
  return result;
#else
  (void)class_text, (void)class_len, (void)path_text, (void)path_len, (void)out, (void)out_len;
  return NT_GUARD_UNSUPPORTED;
#endif
}

int32_t nt_guard_use_grant(const uint8_t *token_text, size_t token_len) {
#ifdef __APPLE__
  char *token = text(token_text, token_len);
  int64_t handle = sandbox_extension_consume(token);
  free(token);
  return handle >= 0 ? NT_GUARD_OK : NT_GUARD_FAILED;
#else
  (void)token_text, (void)token_len;
  return NT_GUARD_UNSUPPORTED;
#endif
}

int32_t nt_guard_system_build(uint8_t *out, size_t out_len, uint64_t *len) {
  *len = 0;
#ifdef __APPLE__
  size_t n = out_len;
  if (sysctlbyname("kern.osversion", out, &n, NULL, 0) != 0 || n == 0) return NT_GUARD_FAILED;
  *len = n - 1;
  return NT_GUARD_OK;
#else
  (void)out, (void)out_len;
  return NT_GUARD_UNSUPPORTED;
#endif
}

int32_t nt_guard_has_no_network(void) {
  /* Really tried, on this machine only: nobody listens on port 1, and to connect for UDP sends nothing. */
  struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(1), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  const int kinds[] = {SOCK_STREAM, SOCK_DGRAM};
  for (int i = 0; i < 2; i++) {
    int fd = socket(AF_INET, kinds[i], 0);
    int denied = (fd < 0 || connect(fd, (struct sockaddr *)&to, sizeof to) != 0) && (errno == EPERM || errno == EACCES);
    if (fd >= 0) close(fd);
    if (!denied) return 0;
  }
  return 1;
}

int32_t nt_guard_is_denied(int32_t what, const uint8_t *name_text, size_t name_len) {
#ifdef __APPLE__
  char *name = text(name_text, name_len);
  int denied = what == 0   ? sandbox_check(getpid(), "mach-lookup", FILTER_GLOBAL_NAME, name)
               : what == 1 ? sandbox_check(getpid(), "file-read-data", FILTER_PATH, name)
               : what == 2 ? sandbox_check(getpid(), "file-write-data", FILTER_PATH, name)
               : what == 3 ? sandbox_check(getpid(), "process-exec*", FILTER_PATH, "/bin/sh")
                           : sandbox_check(getpid(), NULL, FILTER_NONE);
  free(name);
  /* -1 means that it did not understand the question. */
  return denied == 1;
#else
  if (what == 0 || what == 4) return nt_wall_is_entered();
  char *name = text(name_text, name_len);
  if (what == 3) execve("/", (char *[]){NULL}, (char *[]){NULL});
  int fd = what == 3 ? -1 : open(name, what == 1 ? O_RDONLY | O_CLOEXEC : O_WRONLY | O_CLOEXEC);
  int denied = fd < 0 && errno == (what == 3 ? EPERM : EACCES) && nt_wall_is_entered();
  if (fd >= 0) close(fd);
  free(name);
  return denied;
#endif
}
