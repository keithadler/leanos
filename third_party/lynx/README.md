# Lynx 2.9.3

By the Lynx developers, maintained by Thomas E. Dickey, from
<https://invisible-island.net/archives/lynx/tarballs/lynx2.9.3.tar.gz> (SHA-256
`6e99e46980974a6d89eceefbb26ca8c7aa7702b78ecb5bad383b859af225d052` of the file used), under the
GNU General Public License, version 2 ([COPYING](COPYING), [COPYHEADER](COPYHEADER)). The rest of
leanos is not under it: Lynx is a program of its own on the card, `lynx`.

Unchanged: `src/`, `WWW/` and `userdefs.h`, the files leanos builds. `generated/` is what Lynx's own
`configure` and build wrote for leanos, with the options in
[tools/lynx-config.sh](../../tools/lynx-config.sh), which makes this whole folder from an unpacked
Lynx. Left out: its translations, its manual, the settings file that explains every setting
(<https://lynx.invisible-island.net/release/lynx.cfg>), and its https over OpenSSL or GnuTLS (`HTTLS.c`).

leanos's side is in [user/posix/lynx](../../user/posix/lynx): https over BearSSL
([user/posix/tls.c](../../user/posix/tls.c)), its settings (`lynx.cfg`) and its first page (`start.html`).
