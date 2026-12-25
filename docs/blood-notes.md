# Blood notes

Checked with Blood 0.0.23. Add what you learn, with how you checked it.

- **A record that holds a `Vec`, `str` or `Box` can't cross to C** (`extern_signature`), not even as
  `mut` or with `@repr(C)`. Pass a `u64` from `std.hot.box_new` as the callback context.
- **Cache the box key.** `std.hot.with_box_mut` derives its key on each call. In a loop of 10 million
  C-to-Blood callbacks on x86-64, that cost 83 ns a call. With `const KEY: std.hot.BoxKey<T> =
  std.hot.box_key<T>()`, `try_box_ticket`, `box_open` and `box_restore` it cost 20 ns.
- **Claiming a box moves its value out and back**, so box a small struct with a `Box` inside, not a
  large struct.
- **A claimed box is busy.** A nested callback that claims the same handle gets `.Busy`. That is why
  the page must be put back before calling V8.
- **`Box` lends its content for writing as a slice:** `let p = b.view_of_mut()`, then `p[0].field = x`.
- **A trap ends the process** in an executable, also inside a C callback. `defer` does not run.
- **C++ in `c_sources` works:** list the `.cc` file and link `stdc++` on Linux.
- **`std` compresses fast enough for screenshots.** `std.compress.deflate` at level 1 on unfiltered
  pixels took 1.0 ms for a 1280x720 page of text on x86-64 and gave a smaller file than Chromium's.
- **`Vec` has no `resize`** (`Bytes` does). Use `v = Vec.filled(n, 0u8)`.
