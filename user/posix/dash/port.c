/* dash (third_party/dash) as the shell of leanos: its prompt says which folder it is in, and its
   window goes when it ends. */
static const char *const environment[] = {"PS1=$PWD $ ", "ENV=/bin/shrc", 0};
const char *const *const __leanos_environment = environment;
const int __leanos_shell = 1;

#include "../screen.h"
struct scrollback __leanos_history;
