# Blood notes

Traps in Blood 0.0.23 that cost us time. Add yours, with how you checked it.

## Calling C and exporting to it

- **A record that holds a `Vec`, `str` or `Box` can't cross to C** (`extern_signature`), not even as
  `mut` or with `@repr(C)`. Pass a `u64` from `std.hot.box_new` as the callback context.
- **`std.ffi` pointers read only `Copy` data,** so Blood owners can't be reached through a C pointer.
- **C++ in `c_sources` works:** list the `.cc` file and link `stdc++` on Linux.
- **A trap ends the process** in an executable, also inside a C callback. `defer` does not run.
- **In a static library a failed check ends the exported call, not the process** (`tools/build.sh`). The
  call returns zero. What it had open stays behind: `defer` does not run.
- **An exported function costs 25 thread-local lookups to enter and leave on macOS,** where each one is a
  call: 40 ns on an M1 Max, for every property that a script reads. `program/entry_mac.c` does the same steps with
  one lookup. It knows Blood 0.0.23 from the inside, so every other version and every other system gets Blood's
  own entry (`tools/build.sh` chooses). When you change the version of Blood, compare the two again, and run
  `tools/crash-test.mjs --in-call`. Blood could make this file unnecessary by keeping what
  `__blood_export_enter` saves in one thread-local struct.
- **`--emit staticlib` refuses packages that name libraries to link.** `tools/build.sh` builds a copy
  without the names and links them itself.
- **An exported function has no `needs`,** so it provides its services itself.
- **A `bench_` function can't provide an `extern service`,** only `main` and tests can. To time native code,
  build a small executable with `--release`. `dbg` prints nothing there, so use `std.sys.Stdio.write_out`.

## `std.hot` boxes

- **Cache the box key.** `std.hot.with_box_mut` derives its key on each call. In a loop of 10 million
  C-to-Blood callbacks on x86-64, that cost 83 ns a call. With `const KEY: std.hot.BoxKey<T> =
  std.hot.box_key<T>()`, `try_box_ticket`, `box_open` and `box_restore` it cost 20 ns.
- **Claiming a box moves its value out and back**, so box a small struct with a `Box` inside, not a
  large struct.
- **A claimed box is busy.** A nested callback that claims the same handle gets `.Busy`. That is why
  the page must be put back before calling V8.
- **`Box` lends its content for writing as a slice:** `let p = b.view_of_mut()`, then `p[0].field = x`.
- **A nested `with` on a `std.hot` box answers `None`** and says nothing. Take what you need out of the
  page or the realm, let go of it, and only then call what claims it again.
- **A closure that returns the result of another closure can't capture anything** (`view_escapes`).
  Claim the `std.hot` box directly, as `with_row` in `engine/script/lists.blood` does.

## Ownership, views and copies

- **Text parameters should be `view str`,** in services and their layers too. With plain `str`, callers
  that hold a view are refused with `view_escapes` and would have to copy.
- **A cursor that holds a view is hard to rewind.** Copying it and assigning the copy back is refused
  as `LenderKilled`. Save its plain fields instead, as `nt.css.Cursor.spot` and `go` do.
- **A `mut` parameter can't be passed on inside a loop when the same function also takes a closure
  of type `(mut T) -> R`:** the checker calls it a read parameter. An enum in place of the closure works.
- **`match` and `is` hand out copies of what they bind,** so a payload can't be changed through them.
  Keep the part that changes in a struct field beside the enum, or assign a new variant.
- **Patterns can't bind `mut`,** so an `Option<T>` field can't be changed in place through `is .Some(x)`.
  Keep such a field plain where possible.
- **`is .Some(x)` binds a copy** when the value can be copied, so changing `x` changes nothing outside.
- **A struct that holds a `view` can't be changed while something read through that view is in use.**
  Keep what changes in a second struct and pass both, as `Source` and `Tree` in `engine/inspect/ax.blood`.
- **A loop variable is borrowed.** Text cut from it that has to live longer needs `"${part[a..b]}"`.
- **`.clone()` on a `view` gives another view.** `.to_owned()` gives a value to keep or change.
- `row.split("|")` gives views of a `const` text: take them with `[p.clone() for p in ...]`, not `.collect()`.
- **A list comprehension only lends its elements,** also over `move v`. To keep whole structs, use
  `v.retain(...)`, or a loop with `out.push(move e)`.
- A `for` loop only lends its items, also those of a list that nobody else has. `Vec.drain_with { move x => … }`
  gives them away, from first to last.
- **`let l = p.list[i].part` copies when `part` is owned,** also through a method that returns a view. A
  copy of a style sheet for each `insertRule` made 2,000 of them take 27 ms instead of 5. Read through
  small methods that return one field in place.
- **`Vec<u8>` takes slices through `push_bytes`,** `str` through `push`. `extend` wants to own its
  argument.
- **Closures that capture can't be stored,** only passed to a call. Use a private function.

## Language limits

- **`Vec` has no `resize`** (`Bytes` does). Use `v = Vec.filled(n, 0u8)`.
- **`@inline` on a function that passes an indexed place to a closure fails** (`block_expand`: "a mut
  argument that is not a place"), as in `f(mut p[0])`. Without `@inline` it compiles.
- **Enums can't set discriminants.** Variants count from 0 in order. Use `pub const` numbers for wire
  formats.
- **A constant works as a `match` pattern only if it is one literal.** `A + 1` or a struct needs a
  guard. That is why the operation ids in `engine/script` are written out.
- **Array lengths must be written-out numbers.** A constant array may still come from a function,
  which runs at compile time.
- **Slices have no `contains`,** only `Vec` does.
- **`for` and `while` can't be a function's last value.** Use `loop { }` where every way out is a
  `return`.
- **Integers have no `min`, `max` or `clamp` methods.** They are `std.num.min(a, b)` and so on. Floats do.
- **`r#"..."#` strings don't interpolate** `${x}`.
- **`f32.to_i32` traps when the value doesn't fit,** and pages choose sizes and spacing. Clamp first or
  use `to_i32_sat`.
- `Vec.insert` can fail with `std.NotFound`, unlike `push`. A function that calls a service says `needs { ... }`, and lint reports one that says so in vain.
- **`std.Map.get` fails with `std.NotFound`** instead of giving an `Option`: `m.get(k) catch { std.NotFound { .. } => return .None }`.
- **In an `is` pattern, `A | B` means either of the two,** also for flags. To ask for both bits, write
  `c.op == A | B`.
- **A constant needs its full name outside its own namespace,** as in `nt.inspect.role.LINK`. There is
  no way to shorten it, also not in a `match` pattern.
- **Private items are private to their file,** not to the namespace. Leave `priv` off what a sibling
  file needs.
- **`priv fn T.f` can be called only in its own file,** even when `T` is `priv` to the namespace, and
  the error says there is no such method. Make `T` and `f` `pub`, or write a free `priv fn`.
- **Free `priv fn`s share one name space with the rest of the namespace,** so two files can't both have
  a `priv fn px`.
- **Source files can't be symbolic links.**
- **Tables can be computed at compile time.** A `const` array may be the result of an ordinary
  function (`engine/html/tags.blood` fills 996 entries), which reads better than generated literals.

## Build, test and speed

- **A fresh clone needs `blood pkg fetch` before `blood check`** once `package.lock` lists a package.
  Otherwise `check` refuses with "cannot be verified against repository workspace.blood".
- **A failed `assert` cuts long text short.** Print it with `dbg` first and run with `--show-output`.
- **`assert [a, b] == [...]` doesn't print the texts when it fails.** Compare one `str` to see them.
- **AddressSanitizer works on Linux** once `libclang-rt-18-dev` is installed: `blood test -k TEXT --release
  --asan --seeds 0:200`. It also reports leaks, which plain tests can't see. `dbg` prints nothing with
  `--release`.
- **`blood test` skips most tests that passed before on the same code,** but only in the same directory:
  another checkout of the same commit runs them all again. `BLOOD_NO_VERDICT_CACHE=1` runs every test.
- **Nothing is inlined from one source file into another, not even with `@inline`,** unless you build with
  `--lto thin`. `Atom.is_none` had 882 real calls. Full LTO is no better and takes three times as long.
- **`std.sys.Fs.write` waits until the disk has the data,** 4 to 5 ms a file on macOS, twice. Use
  `write_atomic`, which doesn't, unless a file must survive a power cut.
- **`std` compresses fast enough for screenshots.** `std.compress.deflate` at level 1 on unfiltered
  pixels took 1.0 ms for a 1280x720 page of text on x86-64 and gave a smaller file than Chromium's.

## Memory of the compiler

A test of the whole browser once took 13 to 15 GB to build, more than CI's machines have. Two things decide it:

- **For each function, the compiler keeps tables of every type that its arguments can reach.** 400 made-up functions
  with 2,500 types in reach took 2.6 GB, with 600 types 0.9. Most of our functions take a `Page`, which reaches
  over a thousand. So a type that is a world of its own goes behind a number in `std.hot`, as pages themselves do:
  `nt.layout.Kept` is a handle of 270 types and saved a fifth. Whoever makes one closes it, see `Page.end`.
- **Exports are roots, also those of other packages' tests.** Each test holds every `@c_fn` and `@export` of its
  package and of all packages below, with everything they call, and a `provide` of other services in there compiles
  all of it once more. V8's five callbacks for its own tests were in every test of the program. So whatever exports
  is in a package that nothing depends on: `program` (the shipped entry points, and the few tests that need the
  real layers), `tests` (the browser with stand-ins) and `native/v8_tests`.

Not worth trying again: the number of threads and `MALLOC_ARENA_MAX`.
To measure, use a cache of its own (`BLOOD_CACHE_DIR=DIR`, after `blood pkg fetch`) and watch the process's memory.
The highest point is short, right after all functions are checked.
