#!/bin/bash
# Downloads the two Raspberry Pi 4 boot firmware files leanos's card image needs into
# build/firmware/: start4.elf (the GPU's boot program) and fixup4.dat (its memory split), and
# their license, which goes onto the card with them (LICENCE.broadcom: they may be passed on
# unchanged, with it, for use on a Raspberry Pi). They come from
# https://github.com/raspberrypi/firmware, at one release, and are kept only if their SHA-256
# is the one below. FIRMWARE_TAG=... takes another release, unchecked.
set -eu
cd "$(dirname "$0")/.."
PINNED=1.20260915
TAG=${FIRMWARE_TAG:-${1:-$PINNED}}
BASE="https://github.com/raspberrypi/firmware/raw/$TAG/boot"
SUMS="560ead37044d849325755d3684ac1f74654b3ce6450604a42df6dd832cda9ede  start4.elf
d181d5055daebac22513d6904fa9ce21d1e99b852cc391af095ade6f0b45c400  fixup4.dat
c7283ff51f863d93a275c66e3b4cb08021a5dd4d8c1e7acc47d872fbe52d3d6b  LICENCE.broadcom"
mkdir -p build/firmware
tmp=$(mktemp -d build/firmware/new.XXXXXX)
trap 'rm -rf "$tmp"' EXIT
for f in start4.elf fixup4.dat LICENCE.broadcom; do
  echo "downloading $f ($TAG)"
  curl -fsSL --retry 3 -o "$tmp/$f" "$BASE/$f"
done
if [ "$TAG" = "$PINNED" ]; then
  if command -v sha256sum >/dev/null; then sum="sha256sum"; else sum="shasum -a 256"; fi
  (cd "$tmp" && echo "$SUMS" | $sum -c -) || { echo "the firmware is not what was expected: nothing kept" >&2; exit 1; }
else
  echo "release $TAG is not the one leanos was built with ($PINNED): not checked"
fi
mv "$tmp"/* build/firmware/
echo "done: now run make pi-image"
