/* tty-clock (third_party/tty-clock) as the desktop's clock: with seconds, in the middle of its
   window, with the day by name, and looking at the time five times a second, so none is missed. */
static const char *const options[] = {"-s", "-c", "-f", "%A, %B %-d, %Y", "-d", "0", "-a", "200000000", 0};
const char *const *const __leanos_options = options;
