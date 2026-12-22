#!/usr/bin/env python3
"""A text of bc's (its help, its math libraries) as a C string, as its gen/strgen.sh makes it.
Usage: mkbctext.py TEXT OUT.c NAME [LABEL]   (with a LABEL, a library: tabs are dropped)"""
import re
import sys

text, out, name = sys.argv[1:4]
label = sys.argv[4] if len(sys.argv) > 4 else None
lines = [l for l in open(text).read().split("\n")[:-1] if not re.fullmatch(r"\{\{ .* \}\}", l)]
lines = lines[lines.index("") + 1:]             # after the license at the top
c = ""
for l in lines:
    if label:
        l = l.replace("\t", "")
    l = l.replace("\\n", "\\\\n").replace('"', '\\"')
    c += f'"{l}\\n"\n'
short = text.split("/")[-1]
with open(out, "w") as f:
    f.write(f"/* made from {text} by tools/mkbctext.py */\n")
    if label:
        f.write(f'extern const char *{label};\nconst char *{label} = "gen/{short}";\n')
    f.write(f"extern const char {name}[];\nconst char {name}[] =\n{c};\n")
