# leanos

[![Tenet](https://keithadler.github.io/leanviz/data/leanos/badge.svg)](https://keithadler.github.io/leanviz/?p=leanos)

**An operating system for the Raspberry Pi 4 whose kernel decisions are written in Lean 4
and proved correct.**

Who may touch which memory, which device, which file, which task runs next: every one of
those decisions is Lean code, compiled into the kernel image. The theorems are about that
same code, not about a separate specification that could drift from what runs. Underneath,
about 3,100 lines of C and assembly boot the board, write page tables and switch tasks,
but decide nothing.

On top of it is a small but real desktop system: windows, a dock, a file system with a
journal, USB, a network stack, the Lynx web browser, and programs you run from the SD card.
Each of those is confined to exactly what it was given.

![The leanos desktop: Terminal, Clock and the Web browser showing info.cern.ch, with the date in the menu bar](docs/screen.png)

> **Status: a working prototype, and a start.** Everything here runs and is tested on
> QEMU's emulated Raspberry Pi 4 (`raspi4b`). The SD card image for a real Pi 4 builds and
> is checked, but it has **not yet booted on real hardware**.

## Why, and what comes next

Proved kernels exist: seL4, the best known, is written in C and proved in Isabelle/HOL, with a
refinement proof tying the two together, and it remains far more thoroughly verified than
leanos. leanos tries a different route: the kernel's decisions are written *in* Lean, the
language the proofs are in, and that same code is compiled straight into the image a
Raspberry Pi boots. The goal is a **real-world implementation** of that idea: not a model,
but a system you can boot, click around in and try to break.

This is the start. The next steps, in order:

1. **Real hardware.** Boot the image on a physical Raspberry Pi 4 and fix what the emulator
   does not model: the SD controller, the screen, timing, the USB-A ports and the Pi's own
   Ethernet (both drivers are written and tested against models of the hardware, not yet on
   a Pi).
2. **Newer Pis.** The Raspberry Pi 5, whose peripherals sit behind its RP1 chip, and later
   boards. The Lean kernel carries over unchanged; the machine layer and drivers are the work.
3. **Wider.** TLS 1.3, more programs, and the proofs pushed further down into the machine
   layer.

[ROADMAP.md](ROADMAP.md) has the details, and what each stage proved.

## What it does

- **A desktop** at your monitor's own size, up to 1920×1200 (a larger monitor gets the same shape, scaled up): windows you can drag, minimize, zoom and go through with
  Ctrl+O, a menu bar with the date and time in the time zone chosen in Settings, and a dock. Built-in apps: Files, Terminal, Settings,
  Security and Apps (every program on the card, ten to a page; type to find one; Running,
  or Ctrl+Q, lists what runs, and quits a program that hangs); the dock also keeps Clock (tty-clock), Calculator (bc), Web, Shell (dash) and Editor (kilo) from the SD card. It
  starts with a clear desktop; what opens at startup is a list on the SD card (`startup.txt`).
- **Copy, cut and paste, by hand only**: Ctrl+C, Ctrl+X and Ctrl+V (or the Edit menu in
  the menu bar) from Terminal, and into Terminal and the C programs. The display server keeps the clipboard.
  It asks the window in front for its text only when you press Ctrl+C or Ctrl+X, takes the
  answer only from that window, and hands the text only to the window in front when you
  press Ctrl+V. On a cut the window deletes its own selection; the display never deletes
  anything, and a program that does not know cut only copies. No program can read the
  clipboard, or put text on it, by asking.
- **Opening files, by hand only**: Return or a double-click on a file in Files opens it in
  its program (pictures in `view`, text in `kilo`; a program's own file starts it). Files
  cannot start programs: the display server takes its request only right after your key or
  click in Files' window, with that window in front, and passes it to Apps, which starts the
  program and hands it that file. No other program can have a program started, or a file
  handed to one, by asking.
- **Programs from the SD card**: `lynx` (the web browser), `kilo` (a text editor), `lua` (the Lua language),
  `bc` (a calculator), `clock` (tty-clock) and `sh`. All are Unix programs, built from their
  own unchanged source. (The tests boot a card with more on it: games, a paint program, attackers.)
  Up to six run at once, each confined to its own memory, a window, its
  own folder, the files you hand it, and the network only if you allow it.
- **A Unix shell**: `sh` is dash, with 50 tools from sbase in `bin/` (`ls`, `grep`, `sed`, `sort`, `find`,
  `ed` and more): pipes, scripts, jobs, Ctrl-C, and arrows that edit the line and bring old ones back. It is a program
  like the others: it reaches its own folder and what you hand it, and nothing else.
- **Ordinary C programs**: C written for Unix builds against musl, a standard C library, and
  runs in a terminal window, with floating point, `malloc` and files. It is confined like
  any other program: it can break only itself, and reach only the files it was handed. Up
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
- **https**: Lynx on leanos checks every server's certificate against Mozilla's
  roots, and refuses a page whose server cannot prove its name. The encryption (BearSSL, TLS
  1.2) runs inside Lynx, so even leanos's network driver sees only ciphertext.
- **All four cores** run tasks.
- **Verified boot**: every program is measured with SHA-256 and runs only if it matches
  the boot manifest. Flip one bit and it is refused.

![The leanos boot screen, checking each program's SHA-256 against the boot manifest](docs/logo.png)

## What is proved

114 theorems in [`LeanOS/Proofs.lean`](LeanOS/Proofs.lean), [`LeanOS/Tables.lean`](LeanOS/Tables.lean),
[`LeanOS/Bounds.lean`](LeanOS/Bounds.lean), [`LeanOS/Fair.lean`](LeanOS/Fair.lean), [`LeanOS/Xhci.lean`](LeanOS/Xhci.lean), [`LeanOS/Eth.lean`](LeanOS/Eth.lean) and [`LeanOS/Journal.lean`](LeanOS/Journal.lean), for every state the kernel can reach,
under any sequence of system calls with any arguments. Among them:

- **Authority flows only along grants.** A task holds a frame of memory only if a chain of
  grants from its owner could have given it, never with more rights. Only four servers
  (display, files, network, processes) ever hold another task's memory, and what they can pass on
  goes no further than its owner could send it.
  Every other task only ever reaches its own (`confined`).
- **No page is ever both writable and executable.**
- **No forged identity.** Endpoint badges never change, so a server always knows who is
  asking (`file_server_knows_the_sender`).
- **Only verified code runs** in the manifest's slots (`only_verified_runs`).
- **Devices stay with their owners.** Only the display server reaches the screen, only
  the file server the disk, only the USB driver the USB controllers. The controller's DMA
  only ever touches the driver's own memory (`usb_dma_own_memory`), and so does the xHCI
  controller's for the USB-A ports, whose rings and contexts only the kernel writes, in
  memory the driver can only read (`xhci_dma_own_memory`).
- **The hardware is safe from software.** Only Settings changes the board's settings, and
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

**Browse every proof in [LeanViz](https://keithadler.github.io/leanviz/?p=leanos)**: each
theorem's statement, what it uses, what uses it, and the axioms it rests on, re-checked by
[Tenet](https://github.com/keithadler/tenet), an independent Lean 4 kernel (66,608
declarations, 0 rejected). Start with
[`confined`](https://keithadler.github.io/leanviz/?p=leanos#/d/LeanOS.confined),
[`no_write_execute`](https://keithadler.github.io/leanviz/?p=leanos#/d/LeanOS.no_write_execute)
or [`crash_atomic`](https://keithadler.github.io/leanviz/?p=leanos#/d/LeanOS.Journal.crash_atomic).

Every theorem rests only on Lean's standard axioms (checked by `make test`), and
`make mutants` breaks the kernel in 179 specific ways and checks that the proofs reject every
one. [TRUST.md](TRUST.md) says exactly what is proved and what is trusted: the Lean
compiler, a small runtime shim, the machine layer, the MMU model, and the hardware.

## Quick start

Step by step, for macOS and Linux, with a real Pi and troubleshooting:
**[docs/SETUP.md](docs/SETUP.md)**. The short version:

You need, on macOS or Linux:

- Lean 4 via [elan](https://github.com/leanprover/elan) (`lean-toolchain` picks the version)
- LLVM's `clang`, `ld.lld` and `llvm-objcopy` (on macOS: `brew install llvm lld`; elsewhere,
  `make LLVM=/path/to/llvm/bin` if they are not found)
- QEMU 9 or later with `qemu-system-aarch64`
- Python 3

```bash
make          # build build/kernel8.img, the SD card, and check every proof
```

```bash
python3 tools/serve.py
```

Then open http://127.0.0.1:8796. QEMU's Pi 4 runs with no window of its own; the page shows
its screen live and streams the serial console alongside. Click the screen to type and drag
windows. The emulated Pi has a USB network adapter, so Lynx and `ping` reach the internet.

```bash
make run      # or: the same Pi 4, headless, on this terminal's serial console
```

```bash
make test     # 62 tests: proofs, axioms, boot transcript and boot steps, pixels on screen, apps, Apps' pages and type to find, Force Quit, the hardware self-test, Clock's stopwatch and timer, Minesweeper played to a loss and a win, Klondike played to a win, the calendar and its events, Files as a file manager, opening a file from Files in its program, the picture viewer, paint and the BMP files it saves, Terminal's pipes and its text commands (sort, uniq, tr, cut, cal, calc and more), windows, USB, the USB-A ports against a model of the xHCI controller, network, the network service against a hostile program and a server that never finishes, power cuts, the kernel stack, copy and paste, the time zone, the keys a keyboard has (function keys, Shift with the arrows), every limit at once, servers that serve in turn, and fuzzers for system calls, the file server and the display
```

```bash
make mutants  # break the kernel 179 ways; the proofs must reject each (a few minutes)
```

Things to try once it is up:

- Open **Terminal** and type `help`, then `caps`, `ps`, `date` or `ping 10.0.2.2`.
  Tab completes a command or file name, and Up brings back the commands you ran.
- In Terminal, `grep -i tab guide.txt`, `head -n 5 guide.txt`, `cp guide.txt g.txt`, `find`
  and `df` (the card's size and what is free: the file server tells any program totals only).
- In **Files**, press N for a new folder (type its name, Return), select a file and press X,
  open the folder and press V: the file moves there. R renames in place, C marks a copy, and
  Delete on a folder with things in it asks first. The status line says which keys do what.
  Double-click a `.txt` file (or press Return on it) to edit it, a `.bmp` to view it.
- `echo hello > hi.txt`, `ls >> hi.txt`, `cat guide.txt | grep -i tab | wc` and
  `history | tail -n 3`: `>` puts a command's output in a file, `>>` adds it at the end, and
  `|` hands it to grep, head, tail, wc or cat.
- `ls | sort -r | head -n 3`, `cat guide.txt | tr a-z A-Z | head -n 2`, `seq 10 | sort -n -r`,
  `cut -d , -f 2 FILE`, `uniq -c`, `nl`, `tee FILE`, `du`, `tree`, `stat FILE`, `touch FILE`,
  `cal 2 2028`, `calc (2+3)*4`, `time find`, and `!!` or `!3` to run a command from history again.
- Pick a time zone in **Settings**: the menu bar, Clock and Terminal's `date` show the time there.
  The zone and the background you pick there are kept on the card (`settings.txt`).
- Click the **globe** in the dock for Lynx, press `g`, and type an address, such as `en.wikipedia.org`.
- Click the **pencil** in the dock, or `run kilo hi.txt` in Terminal: kilo edits that one file, and can reach nothing else but its
  own folder: Ctrl+S saves, Ctrl+F finds, Ctrl+Q quits. kilo is an ordinary Unix program,
  its source unchanged.
- Click the **Shell** at the end of the dock: `ls /bin`, `seq 5 | sort -r > n; cat n`, `sleep 60 &`, `jobs`, `fg`, then
  Ctrl+C. `cat /welcome.txt` is refused: `run sh welcome.txt` in Terminal hands it that file.
- Run `ls` in Terminal, press Ctrl+C, click the Editor and press Ctrl+V: what `ls` printed is
  in your file.
- `run lynx` (without `-net`) and watch the network refuse it.
- In **Apps**, click **Running** (or press Ctrl+Q): every program from the card that runs,
  its slot, how long it has run and its windows, once a second, those Terminal started
  too. Select one and press Quit (or Delete); it asks "Quit NAME?", and Return (or Quit
  again) stops it, answering or not, as Terminal's `kill SLOT` does. Its window goes.
- Click a window's yellow button: it leaves the screen, and its dock icon gets an amber dot;
  click the icon to bring it back. The green button (or F11) moves a window to the middle
  and back, and Ctrl+O brings the next window to the front (all three are in the Window
  menu too).

## Run it on a Raspberry Pi 4

```bash
tools/fetch-firmware.sh      # once: the Pi's boot firmware, from the Raspberry Pi Foundation
```

```bash
make pi-image                # build/leanos-pi4.img: a FAT boot partition and the data partition
```

```bash
tools/serial.py --summary    # watch it boot over the serial cable, and say where it got to
```

```bash
make pi-selftest             # or: the self-test card, which checks the board in one boot
```

Write `build/leanos-pi4.img` to a microSD card (Raspberry Pi Imager, "Use custom", or
`dd`) and boot a **Raspberry Pi 4 Model B** (not a Pi 5: it is a different machine) with an
HDMI screen and an Ethernet cable. [What to buy](docs/SETUP.md#what-you-need). Every change is
also built by GitHub Actions, which keeps the finished card image with each run (Actions, the
latest build, `leanos-pi4`). leanos draws at the monitor's own size, from
1024×600 to 1920×1200, and fills the card it is on, up to 30 GiB.

What you need to know first:

- **Input on a Pi: the serial console, and the USB-A ports, untried.** A 3.3 V USB-serial
  cable on header pins 6 (ground), 8 (TX) and 10 (RX), 115200 baud (`tools/serial.py --keys
  --mouse`), always works. The USB driver runs the Pi 4's DWC2 controller (the USB-C port)
  and the VL805 behind the PCIe bus (the four USB-A ports), for boot keyboards and mice,
  through hubs, plugged in at any time. The xHCI side is proved on the kernel's part and
  tested against a model of the controller (`test/xhci.sh`), but has not run on a Pi yet
  ([ROADMAP.md](ROADMAP.md), stage 7; docs/SETUP.md, section 5, for what to look for).
- **It has never booted on real hardware.** Likely trouble spots are the SD controller
  (EMMC2), the screen's color order, and timings QEMU does not model. Each boot step is
  announced before it runs, on the serial console, on the screen and (a panic's) on the
  green LED, so whatever works shows where it stops; `make pi-bringup` builds a card whose
  kernel also blinks every step on the LED
  ([docs/SETUP.md](docs/SETUP.md#first-boot-on-a-real-pi-4-what-to-expect)), and `make
  pi-selftest` a card that also checks the memory, the SD card, the clocks, the screen and
  the input at boot, and reports each on serial and in a window
  ([docs/SETUP.md](docs/SETUP.md#one-boot-that-tells-us-everything-the-self-test-card)). `make test`
  checks what can be checked without a Pi: the boot partition is a clean FAT file system,
  and leanos never writes to it.

## How it fits together

[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) explains how the pieces fit, with the
files, types, functions and theorems to look at, and how to make the common changes. In
short:

| Path | What it is |
|---|---|
| [`LeanOS/Kernel.lean`](LeanOS/Kernel.lean) | Every kernel decision: capabilities, mappings, system calls, scheduling, the boot manifest. Compiled into the image. |
| [`LeanOS/Manifest.lean`](LeanOS/Manifest.lean) | The SHA-256 each program in the manifest must match, written by `make` (`tools/mkmanifest.py`). Compiled into the image. |
| [`LeanOS/Proofs.lean`](LeanOS/Proofs.lean) | The theorems about `Kernel.lean`. |
| [`LeanOS/Bounds.lean`](LeanOS/Bounds.lean) | The proof that the kernel's state stays within a fixed number of heap objects. |
| [`LeanOS/Fair.lean`](LeanOS/Fair.lean) | The proofs that a receive takes waiting senders in turn, so none waits for good, and that a ready task runs within 18 timer interrupts. |
| [`LeanOS/Xhci.lean`](LeanOS/Xhci.lean) | A model of the xHCI controller, from its specification, and the proof that it only ever touches the USB driver's memory. |
| [`LeanOS/Arm.lean`](LeanOS/Arm.lean), [`LeanOS/Tables.lean`](LeanOS/Tables.lean) | A model of the MMU's translation walk, and the proof that the page tables give user mode exactly its mappings. |
| [`LeanOS/JournalModel.lean`](LeanOS/JournalModel.lean), [`LeanOS/Journal.lean`](LeanOS/Journal.lean) | The file system journal's model, and the proof that a power cut never leaves a change half done. |
| [`arch/`](arch) | The machine layer: boot, exception vectors, MMU, interrupts, four cores, the SD card, and the boot console (each boot step on serial, on screen and on the LED). It carries out what the Lean kernel returns. |
| [`rt/`](rt) | The bare-metal slice of Lean's runtime: allocator, reference counts, closures. |
| [`user/`](user) | Everything in user space: the display server, the file server, the USB driver and network stack, the apps, and the programs on the card (`user/progs/`). |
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
icons (Fluent Emoji, MIT) keep their own licenses, listed in
[THIRD_PARTY.md](THIRD_PARTY.md). Nothing GPL-licensed goes into the system image.
