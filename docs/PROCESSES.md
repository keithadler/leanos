# Programs that start programs

A C program can `fork`, `exec`, `wait`, `kill` and make pipes, and so can what is written on top of
them: `posix_spawn`, `system`, `popen`. musl's source for these is unchanged.

## What stays as it was

- A program holds no launch capability, and the kernel has no new operation. The boot manifest has
  one new server and one new endpoint, and the proofs cover both (`process_server_knows_the_sender`,
  `process_server_frames`, `nobody_starts_slot0`).
- A child can never reach more than its parent: files, folders, or the network, which it never gets.
- No program can take every slot.

## How it works

**The process server** ([user/proc.c](../user/proc.c), slot 0) is the one a program asks, on its
capability 9 ([user/proc.h](../user/proc.h)). It holds the open slots' launch capabilities.

**fork.** Every program sees its memory at the same addresses, so a copy needs no new kernel
operation. The parent lends its code, and the server starts a free slot with it: the kernel measures
it like any other. The child's first act is to lend the server its memory. The server copies the
parent's into it, and both go on from the same place ([user/posix/leanos.c](../user/posix/leanos.c),
`do_fork`). A parent whose heap has gone past the large run (about 2.8 MiB) cannot fork: `ENOMEM`.

**exec** stops the caller's slot and starts the new program in it. The arguments, the environment and
the open files go along, 16 KiB in all. It runs programs in `bin/` on the card, which every program
may read; `PATH` is `/bin`.

**Files.** The file server gives the child the paths the parent has (`FS_INHERIT`, for the process
server alone). A file open in both has one position, kept by the process server.

**Pipes** are 16 KiB each, in the process server. Reading an empty one waits; writing one nobody reads
ends the writer.

**The terminal.** The first program has the window. The others' terminal is two pipes to it: it draws
what they print and hands them what is typed, while it waits for them. Ctrl-C stops them.

**Families.** What one program started, and they started, is a family: four slots at most, the first
included, so two of the six stay free. When the first ends, the others are stopped.

## What it does not do

- Signals end a process or do nothing: a program cannot catch one.
- The first program must be waiting (for a child, a pipe, the keyboard, or time) for its children's
  output to be drawn.
- A child has no window of its own, and no network.
- Programs not written against musl (`user/progs/`) cannot start others.
