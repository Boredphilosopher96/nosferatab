Does a failed check in Blood end only the call it happened in? The design of lanes in
docs/architecture.md depends on it. Blood catches a trap at an exported function of a library.

    blood build tp --emit staticlib --emit-header tp.h -o libtp.a
    clang -O2 main.c libtp.a -o t && ./t

Linux x86-64, 2026-12-25: 200 of 200 traps caught, also in the thread pool and under a C callback,
while three other threads kept working. An empty exported call costs 6 to 9 ns.
