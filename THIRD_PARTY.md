# Third-party assets

leanos's code is MIT (see [LICENSE](LICENSE)). These are built into the system image or its
card and keep their own licenses. The system itself has
nothing GPL-licensed in it. One program on the card is: Lynx, a program of its own, whose whole source is here.

| Asset | Files | Source | License |
|---|---|---|---|
| Inter 4.1 (Regular, Medium, SemiBold, Bold) | `assets/fonts/*.ttf` | [rsms/inter](https://github.com/rsms/inter) release 4.1 | SIL Open Font License 1.1, [`assets/fonts/OFL.txt`](assets/fonts/OFL.txt) |
| JetBrains Mono 2.304 (Regular), Terminal's font | `assets/fonts/JetBrainsMono-Regular.ttf` | [JetBrains/JetBrainsMono](https://github.com/JetBrains/JetBrainsMono) tag v2.304 | SIL Open Font License 1.1, [`assets/fonts/JetBrainsMono-OFL.txt`](assets/fonts/JetBrainsMono-OFL.txt) |
| Fluent Emoji 3D: Memo, File folder, Laptop, Gear, Locked, Rocket, Alarm clock, Abacus, Shield, Globe with meridians, Snake, Seedling, Game die, Waving hand, Lady beetle, Pencil, Bomb, Spiral calendar, Framed picture, Artist palette, Joker | `assets/icons/*.png` | [microsoft/fluentui-emoji](https://github.com/microsoft/fluentui-emoji) | MIT, [`assets/icons/LICENSE`](assets/icons/LICENSE) |

| BearSSL 0.6, the files Lynx's https needs, unchanged | `third_party/bearssl/` | [bearssl.org](https://bearssl.org/) | MIT, [`LICENSE.txt`](third_party/bearssl/LICENSE.txt) |
| musl 1.2.5, the parts programs use, unchanged | `third_party/musl/` | [musl.libc.org](https://musl.libc.org/) | MIT, [`COPYRIGHT`](third_party/musl/COPYRIGHT) |
| Lua 5.4.8, unchanged | `third_party/lua/` | [lua.org](https://www.lua.org/) | MIT, [`LICENSE`](third_party/lua/LICENSE) |
| kilo, unchanged | `third_party/kilo/` | [antirez/kilo](https://github.com/antirez/kilo) | BSD 2-clause, [`LICENSE`](third_party/kilo/LICENSE) |
| bc 7.0.3, unchanged | `third_party/bc/` | [gavinhoward/bc](https://github.com/gavinhoward/bc) | BSD 2-clause, [`LICENSE.md`](third_party/bc/LICENSE.md) |
| dash 0.5.13.6, unchanged | `third_party/dash/` | [gondor.apana.org.au](http://gondor.apana.org.au/~herbert/dash/) | BSD 3-clause, [`COPYING`](third_party/dash/COPYING) |
| sbase, the tools on the card, unchanged | `third_party/sbase/` | [git.suckless.org](https://git.suckless.org/sbase) | MIT, [`LICENSE`](third_party/sbase/LICENSE) |
| less 710, unchanged | `third_party/less/` | [greenwoodsoftware.com](https://www.greenwoodsoftware.com/less/) | BSD 2-clause, [`LICENSE`](third_party/less/LICENSE) |
| Dropbear 2026.95, its client, unchanged | `third_party/dropbear/` | [matt.ucc.asn.au](https://matt.ucc.asn.au/dropbear/dropbear.html) | MIT-style, [`LICENSE`](third_party/dropbear/LICENSE) |
| tty-clock, unchanged | `third_party/tty-clock/` | [xorg62/tty-clock](https://github.com/xorg62/tty-clock) | BSD 3-clause, [`LICENSE`](third_party/tty-clock/LICENSE) |
| Lynx 2.9.3, the files leanos builds, unchanged | `third_party/lynx/` | [invisible-island.net](https://lynx.invisible-island.net/) | GPL 2.0, [`COPYING`](third_party/lynx/COPYING), [`COPYHEADER`](third_party/lynx/COPYHEADER) |
| ncurses 6.6, the plain library, unchanged | `third_party/ncurses/` | [invisible-island.net](https://invisible-island.net/ncurses/) | MIT-style, [`COPYING`](third_party/ncurses/COPYING) |
| Mozilla's root certificates (as `apps/lynx/roots.bin` on the card) | `third_party/roots/cacert.pem` | [curl.se](https://curl.se/docs/caextract.html) | MPL 2.0 |

The fonts are rasterized and the icons scaled at build time by `tools/mkassets.py` and
`tools/mkicon.py`, which have their own TrueType reader and PNG decoder; the build downloads
nothing.

Not in this repository: the Raspberry Pi boot firmware (`start4.elf` and `fixup4.dat`), which is
the Raspberry Pi Foundation's and is fetched by `tools/fetch-firmware.sh` only when an SD card
image for a real Pi is built. Its license lets it be passed on unchanged, with the license, for
use on a Raspberry Pi. Every card image has all these notices in `licenses.txt`, on its boot
partition.

The leanos logo, the desktop's background pattern (computed by the display server) and the
5×7 fallback font (`user/font5x7.txt`) were made for this project.
