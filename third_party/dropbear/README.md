# Dropbear 2026.95

By Matt Johnston and others, from <https://matt.ucc.asn.au/dropbear/releases/dropbear-2026.95.tar.bz2>
(SHA-256 `931b8ed5e8f5493951af656bf0e52164e7cc49a073f8942fabb580472680ad36`, as published beside it),
under MIT-style licenses ([LICENSE](LICENSE)). It comes with the parts used here of LibTomCrypt and LibTomMath
(public domain, or the Unlicense). Unchanged: the files its client (`ssh` on the card) and
`dropbearkey` are built from. There is no server here. `generated/` is what its own `configure` and build wrote for
leanos ([tools/dropbear-config.sh](../../tools/dropbear-config.sh), which makes this folder from an
unpacked Dropbear) and the list of files taken from the two libraries.

leanos's side is in [user/posix/dropbear](../../user/posix/dropbear): what the client has and has
not (`localoptions.h`), and what a C library elsewhere would have (`port.c`).
