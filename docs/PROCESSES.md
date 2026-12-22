# Programs that start programs: a proposal

Not built. Today a C program that calls `fork`, `posix_spawn`, `system` or `popen` gets
`ENOSYS`. Only Terminal and Apps hold the capabilities that start an open slot, and the manifest
fixes that (`initCaps`, `edge_iff`). This is what it would take to run a shell and Unix tools.

## What should not change

- A program holds no launch capability. `confined` and the authority graph stay as they are.
- A child can never reach more than its parent: files, folders and the network.
- There are six open slots. A program that starts others must not be able to take them all.

## The proposal

**Starting.** `posix_spawn` asks Terminal, or Apps if Terminal did not start the program, over a
new request that the display passes on, as it does when Files asks to open a file. Terminal loads
the file, starts a free slot and hands over the files. The kernel does not change.

**Files.** The file server gives the child some of what the parent holds, and checks it: a new
request, "share with my child", refused for any path or right the parent lacks. The network
passes on only if the parent has it.

**Pipes.** The file server keeps them: a 16 KiB ring, named by a number and shared with a slot
like a file. Reading an empty one answers "wait", which the C runtime turns into a sleep. No
kernel change, but each piece of data is copied twice.

**Waiting.** Exit statuses go through the same path: the child's is kept until its parent asks,
or stops.

**A window.** A child whose input and output are all pipes or files opens none.

**Limits.** A program may have two children at once, and children may not have their own, so two
slots stay free for you.

`fork` itself stays out. It copies a running program, which needs a new kernel operation and new
proofs. `posix_spawn` covers what most tools use, but a shell written around `fork` needs a small
patch.

## What to decide

1. May every program start others, or only those run with a flag, as `run -net` does? The
   flag is safer; it is what this proposal recommends.
2. Are six slots enough? Each takes 8 MiB. More means larger tables in the manifest, and
   proofs checked again (`maxTasks` is 20, and 18 are used).
