# LeanOS

[![Build](https://github.com/keithadler/leanos/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/keithadler/leanos/actions/workflows/build.yml)
[![Tenet](https://keithadler.github.io/leanviz/data/leanos/badge.svg)](https://keithadler.github.io/leanviz/?p=leanos)

**LeanOS is a desktop operating system for the Raspberry Pi 4.** Its kernel uses Lean 4
to decide which memory a program can access, which devices it can control, and when it
gets CPU time. The proofs cover the same Lean functions that compile into the boot image.

[Quick start](#quick-start) · [Why Lean](#why-lean-here) · [Proofs](#what-is-proved) ·
[Architecture](docs/ARCHITECTURE.md) · [Trust assumptions](TRUST.md) · [Roadmap](ROADMAP.md)

> **Prototype** — LeanOS boots and runs in QEMU on an emulated Raspberry Pi 4.
> The SD card image builds and passes offline checks. Booting on a physical Pi 4 remains untested.

![LeanOS desktop with the Shell, Clock and Files open](docs/screen.png)

## Why Lean here?

A bug in a text editor might lose your edits. A bug in the kernel's memory checks
could let that editor overwrite another program. **LeanOS puts proof effort into
rules that every program depends on**, including when a program deliberately tries
to break them.

<p align="center">
  <img src="docs/kernel-boundary.svg" alt="C and assembly carry out Lean kernel decisions. A separate Lean policy checks file access inside the C file server.">
</p>

The [kernel proofs](TRUST.md) cover decisions such as which pages a task may map.
One user-space service uses the same approach. The file server calls a small
[Lean policy](LeanOS/FileAccess.lean) before its C code touches a file.

Consider what happens when you type `run kilo hi.txt` in the Shell. The Shell can
access the whole card. The editor should be able to save `hi.txt` without inheriting
that same access.

1. **Who is asking?** The kernel attaches a sender ID, called a badge, to the
   editor's request. The Lean theorem
   [`file_server_knows_the_sender`](LeanOS/Proofs.lean) proves that the editor
   cannot present itself as the Shell, regardless of the system calls it makes.
2. **May it write this file?** Lean checks the editor's badge, the requested
   rights and the normalized path against the grant table. The
   [proofs](LeanOS/FileAccessProofs.lean) show that a grant for `hi.txt` cannot
   authorize a write to `hi.txt.bak`. Renaming a file requires write access to
   both the old and new paths.
3. **What changes on disk?** The [C file server](user/fs.c) maintains the grants,
   normalizes paths, resolves names and journals writes. These steps still need
   [integration tests](test/fsfuzz.sh). A correct authorization decision depends
   on C supplying the right grants and applying it to the same path.

That division lets ordinary Unix programs like kilo, dash and Lynx run unchanged.
A new editor benefits from the same identity and memory guarantees without needing
a new proof. Writing the editor in Lean would still leave the work of specifying
and proving what a correct edit or save means.

The same distinction applies below the kernel. Lean computes page table entries
and [proves what they map](LeanOS/Tables.lean) against an Arm memory model.
[C and assembly](arch/) install the tables and switch tasks. Those operations,
the compiler, the [runtime](rt/) and the hardware remain part of the
[trusted base](TRUST.md).

## Quick start

On macOS or Linux, follow the [tool installation guide](docs/SETUP.md#1-install-the-tools)
for Lean 4 via elan, LLVM, QEMU 9+, Python 3.9+, Make, Git and curl.

```bash
git clone https://github.com/keithadler/leanos.git
cd leanos
make
python3 tools/serve.py
```

Open [localhost on port 8796](http://127.0.0.1:8796) and click the emulated screen
to type. Open **Shell** in the dock and try the file access example.

```sh
echo hello > hi.txt
run kilo hi.txt
```

Edit the file, save with Ctrl+S and quit with Ctrl+Q. Back in the Shell, type
`cat hi.txt` to see the change. Then start `run lua` and enter
`print(io.open("/hi.txt"))`. Lua gets no grant for that file, so the open should fail.

| From the host terminal | What it does |
| --- | --- |
| `make run` | Boot QEMU with a serial console |
| `make test` | Check proof axioms and run the [test suite](test/all.py), including boot, desktop, network and power loss tests |
| `make mutants` | Introduce deliberate kernel bugs and check that the proofs reject them |

<details>
<summary>More things to try on the desktop</summary>

- Open the **Shell** at the end of the dock and type `help`, then `ls`, `ps`, `date` or `ping 10.0.2.2`.
  It is dash, unmodified, with some fifty tools in `/bin`, and it reaches every file on the card.
- `echo hello > hi.txt`, `grep -i tab guide.txt | wc -l`, `seq 5 | sort -r > n; cat n`,
  `for f in *.txt; do wc $f; done`, `sleep 60 &`, `jobs`, `fg`, then Ctrl+C.
- In **Files**, press N for a new folder (type its name, Return), select a file and press X,
  open the folder and press V: the file moves there. R renames in place, C marks a copy, and
  Delete on a folder with things in it asks first. The status line says which keys do what.
  Double-click a `.txt` file (or press Return on it) to edit it, a `.bmp` to view it.
- Pick a time zone in **Settings**: the menu bar, Clock and the Shell's `date` show the time there.
  The zone and the background you pick there are kept on the card (`settings.txt`).
- Click the **globe** to open **Web**. Click the address bar or press Ctrl+L, enter
  `example.org` and press Return. Click links, use Left and Right for history and
  Page Up and Page Down to scroll. The shell commands are `run -net web` for Web
  and `run -net lynx` for the text browser.
- Open **Calculator** from the dock. Type `12.5*4=`, press Ctrl+C, click the **pencil** and
  press Ctrl+V. **Editor** saves the result in `apps/edit/untitled.txt`. Drag to select text,
  use Ctrl+F to find a word and Ctrl+Z to undo.
- Open **Apps** and type **Calendar** to schedule an event. Select a day, press N, type a title
  and press Return. **Paint** saves your drawing as `apps/paint/untitled.bmp`. Open it in
  **Photos** by double-clicking the file in Files.
- A program started by `run` gets its own folder, the files you name and read access to /bin: `run lua`,
  then `io.open("/welcome.txt")` is refused.
- `run lynx` (without `-net`) and watch the network refuse it.
- In **Apps**, click **Running** (or press Ctrl+Q): every program from the card that runs,
  its slot, how long it has run and its windows, once a second, those the Shell started
  too. Select one and press Quit (or Delete); it asks "Quit NAME?", and Return (or Quit
  again) stops it, answering or not, as the Shell's `stop SLOT` does. Its window goes.
- Click a window's yellow button: it leaves the screen, and its dock icon gets an amber dot;
  click the icon to bring it back. The green button (or F11) moves a window to the middle
  and back, and Ctrl+O brings the next window to the front (all three are in the Window
  menu too).

</details>

## What it does

- **Desktop** — Drag, minimize and zoom windows, manage files and launch apps from the dock.
- **Unix programs** — Run dash, Lua, kilo, bc and Lynx from the SD card, with pipes, jobs and command-line tools.
- **Storage** — A journaled file system supports up to 30 GiB. The [journal proof](LeanOS/Journal.lean) covers a model of recovery after power loss.
- **Hardware and networking** — Four Arm cores, USB input, TCP/IP and HTTPS. QEMU uses a USB network adapter. The Pi's onboard Ethernet and USB-A ports await hardware testing.

<details>
<summary>Desktop controls, program limits and device support</summary>

- **A desktop** at your monitor's own size, up to 1920×1200 (a larger monitor gets the same shape, scaled up): windows you can drag, minimize, zoom and go through with
  Ctrl+O, a menu bar with the date and time in the time zone chosen in Settings, and a dock. Built-in apps: Files, Settings,
  Security and Apps (every program on the card, ten to a page; type to find one; Running,
  or Ctrl+Q, lists what runs, and quits a program that hangs); the dock also keeps Clock (tty-clock), Calculator, Web, Shell (dash) and Editor from the SD card. It
  starts with a clear desktop; what opens at startup is a list on the SD card (`startup.txt`).
- **Copy, cut and paste, by hand only**: Ctrl+C, Ctrl+X and Ctrl+V (or the Edit menu in
  the menu bar) from the programs that know how, and into the Shell and the C programs. The display server keeps the clipboard.
  It asks the window in front for its text only when you press Ctrl+C or Ctrl+X, takes the
  answer only from that window, and hands the text only to the window in front when you
  press Ctrl+V. On a cut the window deletes its own selection; the display never deletes
  anything, and a program that does not know cut only copies. No program can read the
  clipboard, or put text on it, by asking.
- **Opening files, by hand only**: Return or a double-click on a file in Files opens it in
  its program (pictures in Photos, text in Editor; a program's own file starts it). Files
  cannot start programs: the display server takes its request only right after your key or
  click in Files' window, with that window in front, and passes it to Apps, which starts the
  program and hands it that file. No other program can have a program started, or a file
  handed to one, by asking.
- **User-mode apps** load from the SD card. Editor (`edit`), Calculator (`calc`), Calendar
  (`calendar`), Paint (`paint`) and Photos (`view`) draw their own windows in C. They use
  the same file grants and display protocol as other programs. The card also includes
  Lynx, Kilo, Lua, bc, tty-clock and dash. Try `run kilo hi.txt` for the terminal editor.
  Up to six run at once, each confined to its own memory, a window, its
  own folder, the files you hand it, read access to /bin, and the network only if you allow it.
- **A Unix shell**: `sh` is dash, with 50 tools from sbase in `bin/` (`ls`, `grep`, `sed`, `sort`, `find`,
  `ed` and more): pipes, scripts, jobs, Ctrl-C, and arrows that edit the line and bring old ones back. `less` reads
  long files, and `ssh` (Dropbear's client) signs in to other computers, with a password or a key.
  It reaches every file on the card, and what it starts with `run` only what you hand it.
- **Ordinary C programs**: C written for Unix builds against musl, a standard C library, and
  runs in a terminal window, with floating point, `malloc` and files. It is confined like
  any other program: its file access depends on its grants and the shared tools in /bin. Up
  to 2 MiB of code and 4 MiB of memory; folders, and, if started
  with `run -net`, one TCP connection at a time. They can start others: `fork`,
  `exec`, `wait` and pipes, up to three at once, each with what its parent may reach and no more.
  Signal handlers run when the program next makes a system call. No threads.
- **A real file system** on the SD card: up to 30 GiB of it, whatever size of image was written, and 16,382
  files and folders, and a write-ahead journal so
  a power cut never leaves a change half done (proved for a model of the journal, and
  tested by cutting the power twelve times mid-write).
- **USB**: keyboards, mice and touchscreens, and a USB network adapter. The USB controller
  has no IOMMU, so the kernel checks every DMA transfer against the driver's own memory.
- **Networking**: the Pi 4's own Ethernet port, or a USB adapter; DHCP, DNS, ping, TCP; the
  time of day from an NTP server. There is no Wi-Fi.
- **Graphical browsing** runs in a user process. Web draws headings, paragraphs,
  lists, links and images directly into its own window. It reads static HTML and
  plain text, with a 384 KiB response limit and up to four small same-origin PNG
  or JPEG images per page. It has no CSS engine, JavaScript runtime or form submission.
- **HTTPS**: Each browser checks every server's certificate against Mozilla's
  roots, and refuses a page whose server cannot prove its name. The encryption (BearSSL, TLS
  1.2) runs inside the browser, so even leanos's network driver sees only ciphertext.
- **All four cores** run tasks.
- **Boot manifest**: every program listed in the manifest is measured with SHA-256 and runs only if it matches
  the boot manifest. Flip one bit and it is refused.

![The leanos boot screen, checking each program's SHA-256 against the boot manifest](docs/logo.png)

</details>

## What is proved

The [kernel proofs](LeanOS/Proofs.lean) cover every reachable kernel state,
including arbitrary sequences of system calls with arbitrary arguments.
[TRUST.md](TRUST.md) lists the individual guarantees, model assumptions and known gaps.

- **Authority flows only along grants.** A task holds a frame of memory only if a chain of
  grants from its owner could have given it, never with more rights. Only four servers
  (display, files, network, processes) ever hold another task's memory, and what they can pass on
  goes no further than its owner could send it.
  Every other task only ever reaches its own (`confined`).
- **No page is ever both writable and executable.**
- **No forged identity.** Endpoint badges never change, so a server always knows who is
  asking (`file_server_knows_the_sender`).
- **Manifest slots run only code that matches its recorded measurement** (`only_verified_runs`).
- **Devices stay with their owners.** Only the display server reaches the screen, only
  the file server the disk, only the USB driver the USB controllers. The controller's DMA
  only ever touches the driver's own memory (`usb_dma_own_memory`), and so does the xHCI
  controller's for the USB-A ports, whose rings and contexts only the kernel writes, in
  memory the driver can only read (`xhci_dma_own_memory`).
- **Board controls are restricted.** Only Settings changes the board's settings, and
  never overclocks the CPU (`cpu_never_overclocked`). Only the display server can switch the
  machine off. Only the USB driver can set the time.
- **The clock never goes back**, and `sleep` never ends early.
- **Scheduling**: the scheduler picks only ready tasks, and never gives a core a task
  another core is running. A task that a message or an interrupt wakes runs next on the core
  that woke it (`wake_runs_next`, `irq_runs_holder`), so a key reaches the screen about as
  fast beside programs hogging every core as on an idle machine. Every timer tick is round robin,
  so tasks that keep waking each other cannot hold anyone back: a ready task runs within 18
  timer interrupts (`timer_bounded_wait`).
- **Servers serve in turn.** Of the tasks waiting to send to a server, a receive takes the
  first after the one it took last, wrapping around (`recv_in_turn`). So while a task waits
  to send, the server takes at most 17 messages from others (`recv_bounded_wait`), and
  programs in low slots can no longer starve one in a higher slot.
- **The kernel's memory is bounded.** No system call can make the kernel's state grow past
  a fixed size: at most 64 capabilities, 8192 mappings and 8 reply slots per task, and
  447,560 heap objects in all (`stateSize_le`), at most 22.8 MiB under the runtime's layout.
- **Down to the page tables**: Lean computes every translation-table word, and against a
  model of the Armv8-A MMU, user mode reaches exactly its own mappings and nothing of the
  kernel's (`walk_eq_view`).

The [file access proofs](LeanOS/FileAccessProofs.lean) characterize authorization
for any supplied grant table. The theorem `sender_write_grant` connects the kernel’s
sender guarantee to the file server’s write check.
An ordinary program can read `bin/` and its contents without a grant. Writes
always require a matching grant, even under `bin/`.

**Browse proofs in [LeanViz](https://keithadler.github.io/leanviz/?p=leanos)**: each
theorem's statement, what it uses, what uses it, and the axioms it rests on, re-checked by
[Tenet](https://github.com/keithadler/tenet), an independent Lean 4 kernel. Start with
[`confined`](https://keithadler.github.io/leanviz/?p=leanos#/d/LeanOS.confined),
[`no_write_execute`](https://keithadler.github.io/leanviz/?p=leanos#/d/LeanOS.no_write_execute)
or [`crash_atomic`](https://keithadler.github.io/leanviz/?p=leanos#/d/LeanOS.Journal.crash_atomic).

## Run it on a Raspberry Pi 4

The next milestone is a first boot on a physical Pi 4 Model B. The
[hardware guide](docs/SETUP.md#5-run-it-on-a-real-raspberry-pi-4) covers building
and writing the image, wiring the serial console and diagnosing boot failures.
See the [roadmap](ROADMAP.md) for Pi 5 support and plans to extend the proofs.

## How it fits together

[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) explains how the pieces fit, with the
files, types, functions and theorems to look at, and how to make the common changes. In
short:

| Path | What it is |
|---|---|
| [`LeanOS/Kernel.lean`](LeanOS/Kernel.lean) | Every kernel decision: capabilities, mappings, system calls, scheduling, the boot manifest. Compiled into the image. |
| [`LeanOS/Manifest.lean`](LeanOS/Manifest.lean) | The SHA-256 each program in the manifest must match, written by `make` (`tools/mkmanifest.py`). Compiled into the image. |
| [`LeanOS/Proofs.lean`](LeanOS/Proofs.lean) | The theorems about `Kernel.lean`. |
| [`LeanOS/FileAccess.lean`](LeanOS/FileAccess.lean) | Authorization code linked into the C file server, with [proofs](LeanOS/FileAccessProofs.lean) for path matching, permissions and delegation. |
| [`LeanOS/Bounds.lean`](LeanOS/Bounds.lean) | The proof that the kernel's state stays within a fixed number of heap objects. |
| [`LeanOS/Fair.lean`](LeanOS/Fair.lean) | The proofs that a receive takes waiting senders in turn, so none waits for good, and that a ready task runs within 18 timer interrupts. |
| [`LeanOS/Xhci.lean`](LeanOS/Xhci.lean) | A model of the xHCI controller, from its specification, and the proof that it only ever touches the USB driver's memory. |
| [`LeanOS/Arm.lean`](LeanOS/Arm.lean), [`LeanOS/Tables.lean`](LeanOS/Tables.lean) | A model of the MMU's translation walk, and the proof that the page tables give user mode exactly its mappings. |
| [`LeanOS/JournalModel.lean`](LeanOS/JournalModel.lean), [`LeanOS/Journal.lean`](LeanOS/Journal.lean) | The file system journal's model, and the proof that a power cut never leaves a change half done. |
| [`arch/`](arch) | The machine layer: boot, exception vectors, MMU, interrupts, four cores, the SD card, and the boot console (each boot step on serial, on screen and on the LED). It carries out what the Lean kernel returns. |
| [`rt/`](rt) | The bare-metal slice of Lean's runtime: allocator, reference counts, closures. |
| [`user/`](user) | User-space C code including the display server, the file server, the USB driver and network stack, the apps, and the programs on the card (`user/progs/`). |
| [`test/`](test) | `make test` and `make mutants`: boot transcripts, screenshots, the apps, USB, network, power cuts, tampering, fuzzers for system calls, the file server and the display, the kernel stack at its deepest and its bound from the code, the trusted base with every limit reached at once, servers kept busy by low slots, typing while programs hog the CPU. |
| [`tools/`](tools) | Building assets and SD cards, the kernel stack's bound (`stackcheck.py`), each program's code size (`codesize.py`), the browser console (`serve.py`), and the serial console for a real Pi (`serial.py`). |

A system call works like this. The machine layer saves the task's registers and hands the
Lean kernel its state and the call's arguments. Lean returns a new state and a short list of
things to do: set these return registers, print this range, rebuild this task's page
tables, run that task next. The machine layer does exactly that and returns to user mode.
With four cores, one core at a time is in the Lean kernel, and it tells Lean which task each
core is running.

<details>
<summary>The system calls</summary>

| # | Call | Result |
|---|---|---|
| 0 | `write(va, len)` | prints up to 256 bytes of the task's own readable memory |
| 1 | `yield()` | lets the next ready task run |
| 2 | `map(cap, page)` | maps a capability's run of frames at consecutive pages |
| 3 | `unmap(page, count)` | removes mappings |
| 4 | `derive(cap, rights, offset, count)` | a new capability with at most those rights, to the same endpoint or part of the same frames |
| 5 | `exit()` | stops the task |
| 6 | `capinfo(cap)` | what a capability names, and its rights |
| 7 | `whoami()` | the task's number |
| 8 | `send(cap, w0, w1, w2, grant)` | sends three words, and optionally a frame capability, through an endpoint |
| 9 | `recv(cap)` | receives the sender's badge, three words, any granted capability, and a reply slot for a call |
| 10 | `call(cap, w0, w1, w2, grant)` | like send, then waits for the reply |
| 11 | `reply(slot, w0, w1, w2)` | answers a caller; grants nothing and never blocks |
| 12 | `irqwait(cap)` | waits for the interrupt an interrupt capability names |
| 13 | `irqack(cap)` | lets that interrupt fire again |
| 14 | `bootinfo(task)` | whether a task's code matched the manifest, the start of its hash, and whether it runs |
| 15 | `start(cap)` | starts the program slot a launch capability names, taking back what its last run shared |
| 16 | `drop(cap)` | lets go of a capability, and of every page seen only through it |
| 17 | `blockread(cap, index, va, count)` | reads a run of 1 to 32 512-byte blocks of the SD card (count 0 is one) through a block capability, in one command to the card |
| 18 | `blockwrite(cap, index, va, count)` | writes a run of 1 to 32 blocks |
| 19 | `exec(cap, va, len)` | starts an open slot with the program image at `va` |
| 20 | `sleep(ms)` | sleeps at least that long |
| 21 | `power(cap, action)` | switches the machine off or restarts it, through the power capability |
| 22 | `time()` | the kernel's clock: ticks, milliseconds, hours, minutes, seconds, and the time of day |
| 23 | `board(cap, what, value)` | the board, its sensors, the CPU clock (600, 1000 or 1500 MHz) or the activity light |
| 24 | `usb(cap, op, reg, value)` | reads or writes a USB controller register; a transfer starts only into the caller's own memory |
| 25 | `recvt(cap, ms)` | like `recv`, but gives up after that many milliseconds |
| 26 | `stop(cap)` | stops the program in the slot a launch capability names |
| 27 | `setwall(cap, secs)` | through the time capability: says what time of day it is |
| 28 | `xhci(cap, op, x, y, z)` | the xHCI controller: reads or writes a register, runs it, or writes a TRB or 16 bytes of an input context into memory only the kernel writes, after checking every address in it |
| 29 | `eth(cap, op, x, y)` | the Pi 4's Ethernet port: a few checked registers, and frames only in the driver's own memory |
| 30 | `random()` | five random numbers from the board's generator |

Capabilities name a run of physical frames (read, write, execute), an endpoint (receive,
send, grant, and a badge), an interrupt line, a program slot, a run of SD card blocks, or
the machine itself (power, board settings, the USB controller, the time). Everything but
frames is fixed by the boot manifest and never moves.

</details>

## License

MIT, © 2026 Keith Adler. See [LICENSE](LICENSE). The fonts (SIL Open Font License) and
icons of the test programs (Fluent Emoji, MIT) keep their own licenses, listed in
[THIRD_PARTY.md](THIRD_PARTY.md). Nothing GPL-licensed goes into the system image.
