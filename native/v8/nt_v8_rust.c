/* The unwind tables of Rust's core library, which comes with V8's Temporal, name this function. No Rust
 * code here unwinds, since it is built to abort on a panic. Apple's linker leaves the name undefined
 * when it joins objects, so this one stays an object of its own in the archive. */
#include <stdlib.h>

__attribute__((weak, visibility("default"))) void rust_eh_personality(void) { abort(); }
