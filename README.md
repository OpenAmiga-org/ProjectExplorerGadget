# ProjectExplorerGadget

A BOOPSI gadget class for AmigaOS 4 that shows a tree of drawers and
files, like the project view of an IDE: drawers load their entries when
first opened, and entries can be selected (one or many), renamed,
removed and dragged onto drawers. You add it to your program as source.
ProjectExplorerGadget is an [OpenAmiga.org project](http://openamiga.org/?function=gitproject&name=ProjectExplorerGadget).

It is generic: any program with a project view (an editor, an IDE, a
file tool) can use it, and the entries need not even be files, as each is
a label with your own data. It was first written for the project explorer
of iconed. It works in any ReAction program, in C or C++:

    Class *cl = InitProjectExplorerClass();
    Object *tree = NewObject(cl, NULL, GA_ID, GID_TREE, GA_RelVerify, TRUE,
        TREEA_MultiSelect, TRUE, TAG_DONE);
    TreeInsert(tree, win, NULL, TREE_SORTED,
        TRNA_Label, "Images", TRNA_Drawer, TRUE, TAG_DONE);

Built on gadgetclass, scroller.gadget and the AmigaOS interfaces only (no
C library).

Download: not on OS4Depot yet.

## Layout

- `src/`            the class (`projectexplorer.c`, `projectexplorer.h`),
                    the demo (`projectexplorerdemo.c`: the project tree of
                    a software IDE for a made-up C project, with file-type
                    icons, buttons and a context menu) and its `makefile`
- `documentation/`  `projectexplorer.doc`: the Autodoc
- `package/`        the release readme (`ProjectExplorer.readme`:
                    description, how to use the class, version history)
                    and the icons for the archive
- `tools/`          `make_lha.sh` (release archive), `os4depot_submit.py`,
                    `update_readme.py` (the changelog below, from the
                    readme)

## Using it

Add `src/projectexplorer.c` and `src/projectexplorer.h` to your program's
build, open the interfaces the class uses (IExec, IGraphics, IIntuition,
IUtility, IDiskfont, IScroller; `-lauto` does it with newlib), make the
class with `InitProjectExplorerClass()`, make gadgets with
`NewObject(cl, NULL, ...)` and free the class with
`FreeProjectExplorerClass()` when the windows are gone. The class is
private: objects are made with the class pointer, not by name.

On `WMHI_GADGETUP` from the gadget, take its events with
`TreeGetEvent()` until it returns `FALSE`: `TREEV_EXPAND` asks for a
drawer's entries, `TREEV_DROP` reports a drop (move the files, then
`TreeMove()`). The header's notes and `documentation/projectexplorer.doc`
describe every attribute, method and event.

## Building

    cd src && make                 # projectexplorerdemo with ppc-amigaos-gcc
                                   # (make CC=gcc with an SDK that has only gcc)
    tools/make_lha.sh              # release archive -> ~/build/projectexplorergadget/ProjectExplorer.lha
    tools/os4depot_submit.py       # what would go to OS4Depot; --send sends it
                                   # (OS4DEPOT_EMAIL set)

`make_lha.sh` cross-builds the demo in the walkero AmigaOS 4 GCC docker
image (`walkero/amigagccondocker:os4-gcc15-3.7.0`), checks that the
readme's version matches `PROJECTEXPLORER_VERSION`/`PROJECTEXPLORER_REVISION`
in `projectexplorer.h`, sets the Amiga protection bits with arcedit and
updates the changelog here.

## Design notes

- Tasks: GM_GOACTIVE, GM_HANDLEINPUT, GM_GOINACTIVE and GM_HANDLESCROLL
  run on Intuition's input task and never allocate: the rows array has
  room for every node, made when nodes are inserted. The methods that
  change the tree come through `DoGadgetMethod()`, which Intuition keeps
  apart from the input task.
- `TREEM_NODEAT` also runs on the input task (from a context menu hook)
  but is not kept apart from the application: while a changing method
  runs, a counter is raised and `TREEM_NODEAT` answers `TREEHIT_BUSY`.
- Events are queued (32), so a slow program loses none; removing a node
  forgets its queued events.
- Rows are drawn into a one-row friend bitmap and copied in one blit, so
  horizontal and vertical scrolling don't flicker. Without memory for it
  rows are drawn directly, clipped.
- The scrollers are scroller.gadget objects inside the gadget, shown only
  when needed; input on them is passed on with the mouse position moved
  to the scroller's box.
- A dragged selection is marked with a new id on its nodes when the drag
  starts; `TreeNextDropped()` walks the tree for that id.
- RGB label colours are drawn directly on 16-, 24- and 32-bit screens;
  on palette screens shared pens are obtained and released on the
  application task only.

## Changelog

<!-- changelog start: made by tools/update_readme.py from package/ProjectExplorer.readme -->
- **1.0** (2026-12-20): First release, made from the tree gadget of iconed's project explorer.
<!-- changelog end -->

## History

ProjectExplorer was written in December 2026 as the tree gadget of
iconed's project explorer (in C++, in the 32biticoned repository) and
became its own project, in C, on 20 December 2026, with the commit
history of its files.

Public domain, see `LICENSE` (The Unlicense).
