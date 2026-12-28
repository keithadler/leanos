#pragma once
/* What people call a program from the card that every card has: its file keeps the name its
   authors gave it (the shell's `run kilo`). Any other program is called by its file. 0 if so. */
static inline const char *known_name(const char *file) {
    static const char *const names[][2] = {{"sh", "Shell"}, {"calc", "Calculator"}, {"edit", "Editor"},
        {"bc", "bc"}, {"kilo", "Kilo"}, {"calendar", "Calendar"}, {"paint", "Paint"}, {"view", "Photos"}, {"web", "Web"}, {"lynx", "Lynx"}};
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) {
        int k = 0;
        while (file[k] && file[k] == names[i][0][k]) k++;
        if (!file[k] && !names[i][0][k]) return names[i][1];
    }
    return 0;
}
