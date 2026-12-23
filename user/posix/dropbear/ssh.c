/* ssh starts here: Dropbear's own main (third_party/dropbear, unchanged), told of a terminal other
   computers know. The window (user/posix/leanos.c) does what xterm does, as far as programs on
   them go; none of them has heard of TERM=leanos. */
#include <stdlib.h>
#undef main
int dropbear_ssh(int argc, char **argv);
int main(int argc, char **argv) {
    setenv("TERM", "xterm-256color", 1);
    return dropbear_ssh(argc, argv);
}
