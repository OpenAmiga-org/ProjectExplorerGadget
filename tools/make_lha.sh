#!/bin/sh
# Build the ProjectExplorer developer release: $OUT/ProjectExplorer.lha
#
#   tools/make_lha.sh
#
# ProjectExplorer/
#   ProjectExplorer.readme, LICENSE
#   Autodocs/projectexplorer.doc
#   Include/projectexplorer.h
#   Source/projectexplorer.c
#   Demo/projectexplorerdemo (built here), projectexplorerdemo.c, makefile
#
# The demo is cross-built in the walkero OS4 gcc docker image.
# LHA:     LHa for UNIX (level 2 headers), default ~/linux_archivers/lha/lha
# ARCEDIT: host arcedit, sets Amiga protection bits (LHa for UNIX stores Unix ones)
# OUT:     output drawer, default ~/build/projectexplorergadget
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
LHA="${LHA:-$HOME/linux_archivers/lha/lha}"
ARCEDIT="${ARCEDIT:-$HOME/arcedit/bin/arcedit}"
OUT="${OUT:-$HOME/build/projectexplorergadget}"
IMAGE=walkero/amigagccondocker:os4-gcc15-3.7.0
I="$ROOT/package/icons"

ver=$(sed -n 's/^#define PROJECTEXPLORER_VERSION *\([0-9]*\).*/\1/p' "$ROOT/src/projectexplorer.h").$(sed -n 's/^#define PROJECTEXPLORER_REVISION *\([0-9]*\).*/\1/p' "$ROOT/src/projectexplorer.h")
grep -q "^version: $ver\$" "$ROOT/package/ProjectExplorer.readme" || { echo "ProjectExplorer.readme is not version $ver" >&2; exit 1; }
# OS4Depot shows this as the homepage: the OpenAmiga.org project page
URL='http://openamiga.org/?function=gitproject&name=ProjectExplorerGadget'
grep -qxF "url: $URL" "$ROOT/package/ProjectExplorer.readme" || { echo "ProjectExplorer.readme: url must be $URL" >&2; exit 1; }

STAGE="$OUT/stage"
D="$STAGE/ProjectExplorer"
rm -rf "$STAGE"
mkdir -p "$D/Autodocs" "$D/Include" "$D/Source" "$D/Demo"

cp "$ROOT/package/ProjectExplorer.readme" "$ROOT/LICENSE" "$D/"
cp "$ROOT/documentation/projectexplorer.doc" "$D/Autodocs/"
cp "$ROOT/src/projectexplorer.h" "$D/Include/"
cp "$ROOT/src/projectexplorer.c" "$D/Source/"
cp "$ROOT/src/projectexplorerdemo.c" "$D/Demo/"
# the demo's makefile, for this layout
cat > "$D/Demo/makefile" <<'MK'
#
# projectexplorerdemo - example for the ProjectExplorer gadget class
# http://openamiga.org/?function=gitproject&name=ProjectExplorerGadget
#
# "make" builds projectexplorerdemo from this drawer, ../Source/projectexplorer.c
# and ../Include/projectexplorer.h. With an SDK that has only "gcc":
# make CC=gcc
#

CC      = ppc-amigaos-gcc
CFLAGS  = -O2 -Wall -Wextra -Wno-unused-parameter -I../Include
LDFLAGS =
LIBS    = -lauto -lraauto

all: projectexplorerdemo

projectexplorerdemo: projectexplorerdemo.o projectexplorer.o
	$(CC) $(LDFLAGS) -o $@ projectexplorerdemo.o projectexplorer.o $(LIBS)

projectexplorer.o: ../Source/projectexplorer.c ../Include/projectexplorer.h
	$(CC) $(CFLAGS) -c -o $@ ../Source/projectexplorer.c

projectexplorerdemo.o: projectexplorerdemo.c ../Include/projectexplorer.h
	$(CC) $(CFLAGS) -c -o $@ projectexplorerdemo.c

clean:
	rm -f *.o projectexplorerdemo

.PHONY: all clean
MK

# build the demo with that makefile, as a developer would
sudo docker run --rm -u "$(id -u):$(id -g)" -v "$D:/d" -w /d/Demo $IMAGE \
	sh -c 'make -s && ppc-amigaos-strip --strip-all -R .comment projectexplorerdemo && rm -f *.o'

# icons
cp "$I/drawer.info" "$STAGE/ProjectExplorer.info"
for d in Autodocs Include Source Demo; do cp "$I/drawer.info" "$D/$d.info"; done
cp "$I/text.info" "$D/ProjectExplorer.readme.info"
cp "$I/text.info" "$D/Autodocs/projectexplorer.doc.info"
cp "$I/projectexplorerdemo.info" "$D/Demo/"

ARC="$OUT/ProjectExplorer.lha"
rm -f "$ARC"
(cd "$STAGE" && "$LHA" aq2o5 "$ARC" ProjectExplorer.info ProjectExplorer)

L="$STAGE/protect"
"$LHA" lq "$ARC" | awk '{print $NF}' > "$L.all"
grep '/$' "$L.all" > "$L.dirs"
grep -v '/$' "$L.all" > "$L.files"
echo "ProjectExplorer/Demo/projectexplorerdemo" > "$L.exe"
# drawers first: PROTECT on a drawer name also sets everything inside it
"$ARCEDIT" "$ARC" FROM "$L.dirs" PROTECT rwed QUIET
"$ARCEDIT" "$ARC" FROM "$L.files" PROTECT rwd QUIET
"$ARCEDIT" "$ARC" FROM "$L.exe" PROTECT rwed QUIET
"$LHA" t "$ARC" > /dev/null
# the GitHub page's changelog, from the readme
python3 -I "$ROOT/tools/update_readme.py"
echo "ProjectExplorer $ver -> $ARC ($(stat -c %s "$ARC") bytes)"
