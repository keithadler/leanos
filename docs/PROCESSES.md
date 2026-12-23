# Programs that start programs

A C program can `fork`, `exec`, `wait`, `kill` and make pipes, and so can what is written on top of
them: `posix_spawn`, `system`, `popen`. musl's source for these is unchanged.

## What stays as it was

- A program holds no launch capability, and the kernel has no new operation. The boot manifest has
  one server and one endpoint for this, and the proofs cover both (`process_server_knows_the_sender`,
  `process_server_frames`, `nobody_starts_slot0`).
- A child can never reach more files than its parent. It has no network, but for five commands of the
  shell's (below).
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
may read; `PATH` is `/bin`. Any other file is "not a program" (`ENOEXEC`), which a shell takes for a script
and reads itself: that is how `./script` runs.

**Files.** The file server gives the child the paths the parent has (`FS_INHERIT`, for the process
server alone). A file open in both has one position, kept by the process server.

**The shell.** Apps gives one program the whole card: `sh`, from the dock. The file server tells the
process server whether the slot that asks has it (`FS_FOR`), and only for such a slot does it:

- run a program that is not in `bin/` in the caller's place (`kilo notes.txt`, `lua a.lua`), which then
  reaches every file, as in any Unix;
- start a program by itself (`run`, `P_RUN`): in a slot and a window of its own, with its folder, the files
  named and, with `-net`, the network. It is not the shell's child, and reaches nothing else;
- stop a program in an open slot (`stop`, `P_STOP`), and take back its files;
- allow the network to `bin/ping`, `bin/get`, `bin/ip`, `bin/ntp` and `bin/ssh` as it starts them. Any other program
  the shell runs in its own window is refused it. `bin/` is on the card, so whoever can write the whole card
  could put another program under one of those names: the shell, Files, and what the shell runs in its place.

**Pipes** are 16 KiB each, in the process server. Reading an empty one waits; writing one nobody reads
ends the writer.

**The terminal.** The first program has the window. The others' terminal is two pipes to it: it draws
what they print and hands them what is typed, while it waits for them.

**Groups.** Each process is in a group, and the terminal has one in front: a shell's job, or the shell.
Ctrl-C stops the group in front, and only it may read the terminal; a job in the background goes on.
The display server uses Ctrl-C for copying, and tells a window whether a copy came from the keys or
the Edit menu: these windows have nothing to select, so the keys are the program's Ctrl-C and
the menu does nothing.

**Signals.** The runtime keeps a program's handlers and runs them as a system call returns. Its own
`raise`, Ctrl-C (in the first program), a child's end (`SIGCHLD`) and a broken pipe can be caught,
blocked or ignored. From one process to another a signal ends it, unless it ignores that signal.

**Families.** What one program started, and they started, is a family: four slots at most, the first
included, so two of the six stay free. When the first ends, the others are stopped.
`fork` waits up to about a second for a free slot, so a longer pipeline often works, once its first programs are done.

## What it does not do

- A process cannot catch a signal another sends it, and a handler does not interrupt a program that
  computes without system calls. A shell's `while :; do :; done` ends with its window, or Force Quit.
- Nothing stops a program and lets it go on: no Ctrl-Z.
- A shell started inside the shell ends at Ctrl-C.
- The first program must be waiting (for a child, a pipe, the keyboard, or time) for its children's
  output to be drawn.
- A child has no window of its own. `run` starts a program that does.
- Six programs run at once, the shell and each command it runs among them. With all six slots taken the
  shell cannot run a command, not `stop` either: close a window, or quit a program in Apps.
- Programs not written against musl (`user/progs/`) cannot start others.
