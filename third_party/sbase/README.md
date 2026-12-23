# sbase

By suckless.org, from <https://git.suckless.org/sbase>, commit
`52f075d1fbaea818ae220cf90f800cde38d7fe44` (21 December 2026), under the MIT license
([LICENSE](LICENSE)). Unchanged. Only the tools that are on the card are here: what needs users,
signals or devices leanos has not is left out, and so are the shell's own (`test`, `printf`, `pwd`,
`true`, `false`) and `rev`, which at this commit prints its lines as they are. `od -t` with a size,
such as `od -t x1`, does not work at this commit either; `od -b`, `-c` and `-x` do.
