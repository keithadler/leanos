# ncurses 6.6

By Thomas E. Dickey and others, from <https://ftp.gnu.org/gnu/ncurses/ncurses-6.6.tar.gz> (SHA-256
`355b4cbbed880b0381a04c46617b7656e362585d52e9cf84a67e2009b749ff11`), under the license in
[COPYING](COPYING). `ncurses/` and `include/` are unchanged: the sources of the plain library, less
wide characters, tracing, Windows and the tools. `generated/` is what its own build writes for
one system, made for leanos by [tools/ncurses-config.sh](../../tools/ncurses-config.sh). There is no
database of terminals: the one built in is a program's window
([user/posix/leanos.ti](../../user/posix/leanos.ti)).
