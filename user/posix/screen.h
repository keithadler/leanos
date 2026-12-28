#pragma once
#define COLS 80
#define ROWS 24
struct cell { unsigned char c, fg, bg, bold; };

/* Only dash reserves space for old rows. Other programs use the same terminal. */
#define BACK_ROWS 256
struct scrollback {
    struct cell row[BACK_ROWS][COLS];
    int next, count, offset;
};
