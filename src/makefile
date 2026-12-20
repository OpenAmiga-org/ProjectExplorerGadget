#
# ProjectExplorer gadget class - OpenAmiga project ProjectExplorerGadget
# http://openamiga.org/?function=gitproject&name=ProjectExplorerGadget
#
# Builds projectexplorerdemo, which links projectexplorer.o. Applications
# add projectexplorer.c and projectexplorer.h to their own build.
#

CC      = ppc-amigaos-gcc
CFLAGS  = -O2 -Wall -Wextra -Wno-unused-parameter -g
LDFLAGS =
LIBS    = -lauto -lraauto

all: projectexplorerdemo

projectexplorerdemo: projectexplorerdemo.o projectexplorer.o
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

projectexplorer.o: projectexplorer.c projectexplorer.h
	$(CC) $(CFLAGS) -c -o $@ $<

projectexplorerdemo.o: projectexplorerdemo.c projectexplorer.h
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -f *.o projectexplorerdemo

.PHONY: all clean
