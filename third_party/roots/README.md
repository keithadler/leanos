# Root certificates

`cacert.pem` is the list of certificate authorities Mozilla trusts for websites, as the curl
project extracts it (<https://curl.se/docs/caextract.html>, SHA-256
`e356a5219f234da64b8589947e3a6f1ed9fc0906358c8d354d804bf3c0ff2f12`), under the Mozilla Public License 2.0. `tools/mkroots.py` makes from it the file `web` reads
(`apps/web/roots.bin` on the card) and the hash built into `web`.

To update it: download the new `cacert.pem`, check it against the SHA-256 published beside it,
replace this one and its hash above, and build a new card. Roots come and go slowly; a card a
year or two old still opens nearly everything.
