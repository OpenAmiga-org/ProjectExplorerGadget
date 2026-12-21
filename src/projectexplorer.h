/*
** File:        projectexplorer.h
** Description: ProjectExplorer gadget class: a tree of entries (drawers
**              and files) for a project explorer, with lazy loading,
**              multiple selection and drag and drop.
**
** OpenAmiga.org
** This file is part of the OpenAmiga "ProjectExplorerGadget" project.
**
** For more information look at:
** http://openamiga.org/?function=gitproject&name=ProjectExplorerGadget
**
** Public domain: see LICENSE in the release archive.
**
** Change history:
**  2026-12-17 orgin, created for iconed's project explorer (C++)
**  2026-12-18 orgin, label styles and colours, multiple selection
**  2026-12-20 orgin, 1.0: its own project, in C
*/

#ifndef PROJECTEXPLORER_H
#define PROJECTEXPLORER_H

/* ProjectExplorer: a private BOOPSI gadget class (subclass of gadgetclass)
   showing a tree of entries for the project view of any program (an
   editor, an IDE, a file tool); first written for iconed's project
   explorer. Entries are only labels with your own data: they need not be
   files. You add projectexplorer.c and projectexplorer.h to your program
   (C or C++).

   Making it
     The class uses IExec, IGraphics, IIntuition, IUtility, IDiskfont and
     IScroller (gadgets/scroller.gadget): open them first (libauto does).
     Class *cl = InitProjectExplorerClass();   once, before any object
     Object *tree = NewObject(cl, NULL, GA_ID, 1, GA_RelVerify, TRUE, ...);
     ...
     DisposeObject(tree); FreeProjectExplorerClass();
   It works as a child of a ReAction layout (GM_DOMAIN, GM_LAYOUT) and
   draws with the screen's DrawInfo pens and font (or GA_TextAttr).

   Entries
     A struct TreeNode is one entry: a label, the application's tn_UserData,
     and the TNF_ flags. The fields are read only: change them with the
     methods. A node with TNF_DRAWER can have children and shows an
     open/close mark. A drawer is "loaded" (TNF_LOADED) once the class has
     asked the application for its children (TREEV_EXPAND); a loaded drawer
     without children shows no mark. Top-level entries are the children of
     an invisible root (TREEA_Root), given as NULL parent to the methods.

   Methods (DoGadgetMethod() once the gadget is in a window, so that it
   redraws and is in step with the input task; IDoMethod() before that).
   The inline helpers at the end of this file wrap them.
     TREEM_INSERT  insert a node under parent (NULL: the root) after a node,
                   or TREE_FIRST, TREE_LAST, TREE_SORTED (drawers first, then
                   by label without case). Tags: TRNA_Label (copied),
                   TRNA_UserData, TRNA_Drawer, TRNA_Open, TRNA_Loaded, TRNA_Image,
                   TRNA_Style, TRNA_Pen, TRNA_Color (see Label styles),
                   TRNA_Selected (see Multiple selection).
                   Returns the node or NULL.
     TREEM_REMOVE  remove a node with all its children.
     TREEM_CLEAR   remove all children of a node (NULL: the whole tree).
     TREEM_SETNODE change a node: the same tags as TREEM_INSERT.
                   TRNA_Loaded FALSE asks for the children again on next open.
     TREEM_MOVE    move a node (with its children) under another parent.
     TREEM_MAKEVISIBLE  open the node's parents and scroll it into view.
                   Returns FALSE (and opens nothing) if a parent is not
                   loaded.
     TREEM_GETEVENT  take the oldest mouse event (see Notification).
     TREEM_FREEPENS  give back the palette pens of TRNA_Color (see Label
                   styles); the next layout on a screen takes them again.
     TREEM_KEY     a raw key and qualifier from the application's
                   WMHI_RAWKEY (WINDOW_Qualifier): cursor up/down move the
                   selection (Alt: a page; Shift: a page without
                   multi-select, else it extends the selection), Page
                   Up/Down a page, Home/End to the first/last row (Shift
                   extends as with the cursor keys), left
                   closes or goes to the parent, right opens or goes to the
                   first child, Return/Enter is TREEV_ACTIVATE, Space (multi-
                   select) adds or takes out the current node. Returns the
                   TREEV_ event (TREEV_NONE: the key was not used).
     TREEM_SELECT  change the selection (TreeSelect(), modes TREESEL_).
     TREEM_SCROLL  scroll by rows and pixels (for a wheel the application
                   handles itself).
     TREEM_NODEAT  the entry at window coordinates x, y. Safe to call from a
                   WA_ContextMenuHook (Intuition's input task): it takes no
                   semaphore, allocates nothing and does no DOS. *where gets
                   TREEHIT_NODE, TREEHIT_ROOT (empty space below the last
                   entry), TREEHIT_OUTSIDE (not over the list: outside the
                   gadget, on a scroller) or TREEHIT_BUSY (the application
                   task was changing the tree right then: try nothing).
                   The node is only good while the tree does not change:
                   check it again when the menu pick arrives.
     Many changes at once (filling a drawer): set TREEA_Quiet TRUE first,
     then FALSE (with SetGadgetAttrs()) to draw once at the end.

   Notification
     A mouse action that ends with an event ends the gadget with GMR_VERIFY:
     with GA_RelVerify, window.class gives WMHI_GADGETUP with GA_ID (its
     code is not the event: window.class shifts it). The event is queued
     (32 kept): on WMHI_GADGETUP take all of them with TREEM_GETEVENT
     (TreeGetEvent()) until it returns FALSE. Nothing is lost if the
     application is slow, and a node removed meanwhile drops its events.
     TREEA_Event, TREEA_EventNode and TREEA_DropTarget only tell the latest.
     The gadget also sends OM_NOTIFY with GA_ID, TREEA_Event and
     TREEA_EventNode. TREEM_KEY returns its event instead (not queued).
     TREEV_SELECT    a click changed the selection; TREEA_EventNode is the
                     node clicked (after a Ctrl+click it may be unselected)
     TREEV_ACTIVATE  double-click, or Return in TREEM_KEY
     TREEV_EXPAND    a drawer was opened for the first time: insert its
                     children now (TREEM_INSERT with it as parent)
     TREEV_OPEN      a loaded drawer was opened
     TREEV_CLOSE     a drawer was closed (a selection inside it moves to
                     the drawer, without a TREEV_SELECT)
     TREEV_DROP      TREEA_EventNode was dragged onto the drawer
                     TREEA_DropTarget (NULL: the root). The tree is not
                     changed: move the files, then TREEM_MOVE.
     TREEV_DROPOUT   (TREEA_DragOut) TREEA_EventNode was dragged out and
                     released outside the gadget, at te_X, te_Y (window
                     coordinates; also TREEA_DropX/Y). The application
                     decides what it means, for instance a drop on another
                     of its gadgets. The tree is not changed.

   Multiple selection (TREEA_MultiSelect, TRUE)
     Every selected node has TNF_SELECTED; TREEA_Selected is the current
     node (the last clicked or moved to), which may be unselected after a
     Ctrl+click. Click: just that node. Ctrl+click: add or take out.
     Shift+click: the shown rows from the anchor (the last plain or Ctrl
     click) to it; Ctrl+Shift+click adds them. A click on a selected node
     keeps the selection until the button is released without a drag, so
     the whole selection can be dragged. Keys (TREEM_KEY): Shift+cursor
     extends from the anchor, Space adds or takes out the current node,
     Alt+cursor moves a page (also Shift+cursor without multi-select).
     A drawer that closes takes the selected nodes inside out of the
     selection and is selected itself instead.
     Reading: TreeNextSelected(), TREEA_NumSelected. Setting:
     TREEM_SELECT (TreeSelect(), modes TREESEL_), TRNA_Selected; setting
     TREEA_Selected is TREESEL_ONLY (all others are taken out). A
     TREEV_SELECT comes whenever a click or key changes the selection.
     Hidden nodes (inside a closed drawer) are not selected: TRNA_Selected
     and TREESEL_ADD/TOGGLE leave them out, and a node moved or inserted
     into a closed drawer leaves the selection. Only TREEA_Selected and
     TREESEL_ONLY take a hidden node (to show it with TreeMakeVisible()).
     Without multi-select TNF_SELECTED marks the one selected node, and
     TREEM_SELECT/TRNA_Selected select just that node.

   Drag and drop
     Dragging an entry onto a drawer entry, or onto the empty space below
     the last entry (the root), highlights the target if the drop is
     allowed. Never allowed: onto itself, into its own children, onto a
     non-drawer, onto the parent it is already in. With multi-select a
     selected entry drags the whole selection (te_DragId not 0: take the
     entries with TreeNextDropped()); then the drop is refused if the
     target is one of them or inside one, or all are in it already. The
     entries are marked when the drag starts, so take them when the
     TREEV_DROP arrives: a later drag of some of them marks them anew.
     With TREEA_DragOut TRUE a drag may also end outside the gadget:
     nothing is highlighted there, the list scrolls only while the pointer
     is just above or below it, and a release outside the gadget's box
     gives TREEV_DROPOUT (te_DragId and TreeNextDropped() as for a
     TREEV_DROP; the drop hook is not asked). TREEA_DragDrop FALSE with
     TREEA_DragOut TRUE: entries can only be dragged out.
     While a drag lasts the window has the drag-and-drop pointer
     (POINTERTYPE_DRAGANDDROP); when it ends, however it ends, the window
     gets its default pointer back (SetWindowPointer() without tags). A
     window with a pointer of its own (WA_Pointer, WA_PointerType,
     WA_BusyPointer) sets it again after the drag, or turns this off with
     TREEA_DragPointer FALSE.
     TREEA_DropHook can
     refuse more: it is called with the tree as object and a struct
     TreeDropMsg as message, on Intuition's input task (same rules as
     TREEM_NODEAT), and returns TRUE to allow. It must call no method of
     the tree; TreeNextDraggedIn(tdm_Root, tdm_DragId, prev) gives the
     dragged entries.
     A drawer that is not loaded (TNF_LOADED clear) has not got its entries
     yet: insert or move nothing into it (the entry comes with the others
     when it is opened); remove the dragged entry instead.

   Label styles
     TRNA_Style: FSF_BOLD, FSF_ITALIC, FSF_UNDERLINED (soft styles of the
     font, measured with them). TRNA_Pen: a DrawInfo pen ID such as
     HIGHLIGHTTEXTPEN, -1 for none. TRNA_Color: an RGB colour 0x00RRGGBB
     (the top byte 0; TNCOLOR_NONE for none), before TRNA_Pen if both are
     given. On a 16-, 24- or 32-bit screen it is drawn exactly. On a palette
     screen the class obtains the nearest shared pen (ObtainBestPen, at a
     layout on the application task) and releases it when the node goes or
     its colour changes. Those pens belong to the screen, so before the
     screen can close while the gadget lives on (WM_CLOSE or iconify of its
     window, a screen change) call TREEM_FREEPENS (TreeFreePens()); disposing
     of the gadget frees them too, so dispose before the screen closes.
     A selected entry keeps FILLTEXTPEN (and its style).

   Images
     TRNA_Image is an optional image object (imageclass) drawn before the
     label, at most the row's height (the font's height plus 2) high.

   GA_Disabled
     ignores the mouse but draws no ghosting.

   Scrollers
     Vertical and horizontal scrollers show inside the gadget only when the
     tree does not fit. The mouse wheel works through window.class's built-in
     scrolling (GM_HANDLESCROLL; give the window WINDOW_BuiltInScroll, TRUE
     if it has an IDCMP hook), or through TREEM_SCROLL. */

#include <exec/types.h>
#include <stdarg.h>
#include <intuition/classes.h>
#include <intuition/gadgetclass.h>
#include <utility/tagitem.h>
#include <proto/intuition.h>

/* The tags of a VARARGS68K helper. GCC's own stdarg.h passes &(ap) to the
   builtin, which GCC 14 and later refuse in C; the builtin takes ap. */
#if defined(__GNUC__) && defined(__amigaos4__)
#define TREE_LINEARTAGS(ap) ((struct TagItem *)__builtin_getlinearva(ap))
#else
#define TREE_LINEARTAGS(ap) va_getlinearva(ap, struct TagItem *)
#endif

/* The release this header belongs to (1.0) */
#define PROJECTEXPLORER_VERSION  1
#define PROJECTEXPLORER_REVISION 0

#ifdef __cplusplus
extern "C" {
#endif

struct TreeNode
{
    struct TreeNode *tn_Parent;   /* NULL for the root */
    struct TreeNode *tn_Next;     /* siblings, NULL at the ends */
    struct TreeNode *tn_Prev;
    struct TreeNode *tn_First;    /* children */
    struct TreeNode *tn_Last;
    STRPTR tn_Label;
    APTR tn_UserData;
    uint32 tn_Flags;              /* TNF_ */
    Object *tn_Image;
    int16 tn_ImageWidth;
    int16 tn_ImageHeight;
    int16 tn_Depth;               /* 0 for top-level entries */
    int16 tn_TextWidth;           /* private */
    uint16 tn_Style;              /* FSF_BOLD, FSF_ITALIC, FSF_UNDERLINED */
    int16 tn_Pen;                 /* DrawInfo pen ID, -1: TEXTPEN */
    uint32 tn_Color;              /* 0xRRGGBB if TNF_COLOR */
    int32 tn_ColorPen;            /* private */
    uint32 tn_DragId;             /* private: see TreeNextDropped() */
};

#define TNF_DRAWER 0x0001         /* can have children */
#define TNF_OPEN   0x0002         /* children shown */
#define TNF_LOADED 0x0004         /* children were asked for */
#define TNF_COLOR  0x0008         /* the label has its own colour, tn_Color */
#define TNF_SELECTED 0x0010       /* in the selection */

/* Attributes */
#define TREEA_Dummy       (TAG_USER + 0x7E1000)
#define TREEA_Selected    (TREEA_Dummy + 1)  /* ISG  struct TreeNode * */
#define TREEA_Top         (TREEA_Dummy + 2)  /* .SG  first visible row */
#define TREEA_Event       (TREEA_Dummy + 3)  /* ..GN TREEV_ */
#define TREEA_EventNode   (TREEA_Dummy + 4)  /* ..GN struct TreeNode * */
#define TREEA_DropTarget  (TREEA_Dummy + 5)  /* ..G  struct TreeNode *, NULL: root */
#define TREEA_DropHook    (TREEA_Dummy + 6)  /* ISG  struct Hook * */
#define TREEA_DragDrop    (TREEA_Dummy + 7)  /* ISG  BOOL, default TRUE */
#define TREEA_Root        (TREEA_Dummy + 8)  /* ..G  struct TreeNode * */
#define TREEA_MinRows     (TREEA_Dummy + 9)  /* I..  rows in the minimum size, default 3 */
#define TREEA_MinChars    (TREEA_Dummy + 10) /* I..  characters across, default 10 */
#define TREEA_Quiet       (TREEA_Dummy + 11) /* ISG  BOOL: no drawing (many changes); FALSE redraws */
#define TREEA_MultiSelect (TREEA_Dummy + 12) /* IS.  BOOL, default FALSE */
#define TREEA_NumSelected (TREEA_Dummy + 13) /* ..G  uint32: nodes with TNF_SELECTED */
#define TREEA_DragOut     (TREEA_Dummy + 14) /* ISG  BOOL, default FALSE: TREEV_DROPOUT */
#define TREEA_DropX       (TREEA_Dummy + 15) /* ..G  int32: window x of the last TREEV_DROPOUT */
#define TREEA_DropY       (TREEA_Dummy + 16) /* ..G  int32: window y of the last TREEV_DROPOUT */
#define TREEA_DragPointer (TREEA_Dummy + 17) /* ISG  BOOL, default TRUE: drag-and-drop pointer */

/* Node tags (TREEM_INSERT, TREEM_SETNODE) */
#define TRNA_Label    (TREEA_Dummy + 101)  /* CONST_STRPTR, copied */
#define TRNA_UserData (TREEA_Dummy + 102)  /* APTR */
#define TRNA_Drawer   (TREEA_Dummy + 103)  /* BOOL */
#define TRNA_Open     (TREEA_Dummy + 104)  /* BOOL */
#define TRNA_Loaded   (TREEA_Dummy + 105)  /* BOOL */
#define TRNA_Image    (TREEA_Dummy + 106)  /* Object *, NULL for none; not disposed */
#define TRNA_Style    (TREEA_Dummy + 107)  /* uint32 FSF_BOLD | FSF_ITALIC | FSF_UNDERLINED, 0 plain */
#define TRNA_Pen      (TREEA_Dummy + 108)  /* int32 DrawInfo pen ID (TEXTPEN...), -1: none */
#define TRNA_Color    (TREEA_Dummy + 109)  /* uint32 0xRRGGBB, TNCOLOR_NONE: none */
#define TRNA_Selected (TREEA_Dummy + 110)  /* BOOL: in the selection (single-select: the one) */

#define TNCOLOR_NONE 0xFFFFFFFF

/* Events */
#define TREEV_NONE     0
#define TREEV_SELECT   1
#define TREEV_ACTIVATE 2
#define TREEV_EXPAND   3
#define TREEV_OPEN     4
#define TREEV_CLOSE    5
#define TREEV_DROP     6
#define TREEV_DROPOUT  7

/* TREEM_NODEAT results */
#define TREEHIT_OUTSIDE 0
#define TREEHIT_NODE    1
#define TREEHIT_ROOT    2
#define TREEHIT_BUSY    3

/* TREEM_INSERT positions */
#define TREE_FIRST  ((struct TreeNode *)0)
#define TREE_LAST   ((struct TreeNode *)1)
#define TREE_SORTED ((struct TreeNode *)2)

/* Methods */
#define TREEM_Dummy       (0x7E1000)
#define TREEM_INSERT      (TREEM_Dummy + 1)
#define TREEM_REMOVE      (TREEM_Dummy + 2)
#define TREEM_CLEAR       (TREEM_Dummy + 3)
#define TREEM_SETNODE     (TREEM_Dummy + 4)
#define TREEM_MOVE        (TREEM_Dummy + 5)
#define TREEM_MAKEVISIBLE (TREEM_Dummy + 6)
#define TREEM_KEY         (TREEM_Dummy + 7)
#define TREEM_SCROLL      (TREEM_Dummy + 8)
#define TREEM_NODEAT      (TREEM_Dummy + 9)
#define TREEM_GETEVENT    (TREEM_Dummy + 10)
#define TREEM_FREEPENS    (TREEM_Dummy + 11)  /* struct tpNode, node unused */
#define TREEM_SELECT      (TREEM_Dummy + 12)

/* TREEM_SELECT modes */
#define TREESEL_ONLY   0  /* just this node (NULL: none), it becomes current */
#define TREESEL_ADD    1  /* add it, it becomes current */
#define TREESEL_REMOVE 2  /* take it out */
#define TREESEL_TOGGLE 3  /* add or take out, it becomes current */
#define TREESEL_CLEAR  4  /* none selected (node unused) */

struct tpInsert       /* TREEM_INSERT */
{
    uint32 MethodID;
    struct GadgetInfo *tpi_GInfo;
    struct TreeNode *tpi_Parent;
    struct TreeNode *tpi_After;
    struct TagItem *tpi_Tags;
};

struct tpNode         /* TREEM_REMOVE, TREEM_CLEAR, TREEM_MAKEVISIBLE, TREEM_FREEPENS */
{
    uint32 MethodID;
    struct GadgetInfo *tpn_GInfo;
    struct TreeNode *tpn_Node;
};

struct tpSetNode      /* TREEM_SETNODE */
{
    uint32 MethodID;
    struct GadgetInfo *tps_GInfo;
    struct TreeNode *tps_Node;
    struct TagItem *tps_Tags;
};

struct tpMove         /* TREEM_MOVE */
{
    uint32 MethodID;
    struct GadgetInfo *tpm_GInfo;
    struct TreeNode *tpm_Node;
    struct TreeNode *tpm_Parent;  /* NULL: the root */
    struct TreeNode *tpm_After;   /* as for TREEM_INSERT */
};

struct tpKey          /* TREEM_KEY */
{
    uint32 MethodID;
    struct GadgetInfo *tpk_GInfo;
    uint32 tpk_Code;              /* raw key code */
    uint32 tpk_Qualifier;
};

struct tpScroll       /* TREEM_SCROLL */
{
    uint32 MethodID;
    struct GadgetInfo *tpsc_GInfo;
    int32 tpsc_Rows;              /* down if positive */
    int32 tpsc_Pixels;            /* right if positive */
};

struct tpNodeAt       /* TREEM_NODEAT, returns struct TreeNode * */
{
    uint32 MethodID;
    struct GadgetInfo *tpa_GInfo; /* unused */
    int32 tpa_X;                  /* window coordinates */
    int32 tpa_Y;
    uint32 *tpa_Where;            /* TREEHIT_, may be NULL */
};

struct TreeEvent      /* TREEM_GETEVENT */
{
    uint32 te_Event;              /* TREEV_ */
    struct TreeNode *te_Node;
    struct TreeNode *te_Target;   /* TREEV_DROP: the drawer, NULL: root */
    uint32 te_DragId;             /* TREEV_DROP(OUT) of a selection: see TreeNextDropped() */
    int32 te_X, te_Y;             /* TREEV_DROPOUT: where, window coordinates */
};

struct tpSelect       /* TREEM_SELECT */
{
    uint32 MethodID;
    struct GadgetInfo *tpse_GInfo;
    struct TreeNode *tpse_Node;
    uint32 tpse_Mode;             /* TREESEL_ */
};

struct tpGetEvent     /* TREEM_GETEVENT, returns TRUE if one was taken */
{
    uint32 MethodID;
    struct GadgetInfo *tpg_GInfo;
    struct TreeEvent *tpg_Event;
};

struct TreeDropMsg    /* TREEA_DropHook */
{
    struct TreeNode *tdm_Source;  /* the entry under the pointer at the start */
    struct TreeNode *tdm_Target;  /* NULL: the root */
    uint32 tdm_DragId;            /* not 0: a selection is dragged (TreeNextDraggedIn) */
    struct TreeNode *tdm_Root;    /* TREEA_Root */
};

Class *InitProjectExplorerClass(void);
void FreeProjectExplorerClass(void);

/* Helpers: win may be NULL before the gadget is in a window. */
static inline uint32 TreeMethod(Object *tree, struct Window *win, Msg msg)
{
    if (win != NULL)
        return IIntuition->DoGadgetMethodA((struct Gadget *)tree, win, NULL, msg);
    return IIntuition->IDoMethodA(tree, msg);
}

/* TreeInsert(tree, win, parent, after, TRNA_Label, "x", ..., TAG_DONE):
   tag/value pairs ending in TAG_DONE, as NewObject(). */
static inline struct TreeNode *TreeInsertA(Object *tree, struct Window *win,
    struct TreeNode *parent, struct TreeNode *after, struct TagItem *tags)
{
    struct tpInsert m = {TREEM_INSERT, NULL, parent, after, tags};

    return (struct TreeNode *)TreeMethod(tree, win, (Msg)&m);
}

static inline struct TreeNode * VARARGS68K TreeInsert(Object *tree, struct Window *win,
    struct TreeNode *parent, struct TreeNode *after, ...)
{
    va_list ap;
    struct TreeNode *n;

    va_startlinear(ap, after);
    n = TreeInsertA(tree, win, parent, after, TREE_LINEARTAGS(ap));
    va_end(ap);
    return n;
}

/* TreeSetNode(tree, win, node, TRNA_Label, "y", ..., TAG_DONE) */
static inline void TreeSetNodeA(Object *tree, struct Window *win, struct TreeNode *node, struct TagItem *tags)
{
    struct tpSetNode m = {TREEM_SETNODE, NULL, node, tags};

    TreeMethod(tree, win, (Msg)&m);
}

static inline void VARARGS68K TreeSetNode(Object *tree, struct Window *win, struct TreeNode *node, ...)
{
    va_list ap;

    va_startlinear(ap, node);
    TreeSetNodeA(tree, win, node, TREE_LINEARTAGS(ap));
    va_end(ap);
}

static inline void TreeRemove(Object *tree, struct Window *win, struct TreeNode *node)
{
    struct tpNode m = {TREEM_REMOVE, NULL, node};

    TreeMethod(tree, win, (Msg)&m);
}

static inline void TreeClear(Object *tree, struct Window *win, struct TreeNode *node)
{
    struct tpNode m = {TREEM_CLEAR, NULL, node};

    TreeMethod(tree, win, (Msg)&m);
}

static inline BOOL TreeMakeVisible(Object *tree, struct Window *win, struct TreeNode *node)
{
    struct tpNode m = {TREEM_MAKEVISIBLE, NULL, node};

    return (BOOL)TreeMethod(tree, win, (Msg)&m);
}

/* Before the window closes or iconifies with the gadget kept (palette pens). */
static inline void TreeFreePens(Object *tree, struct Window *win)
{
    struct tpNode m = {TREEM_FREEPENS, NULL, NULL};

    TreeMethod(tree, win, (Msg)&m);
}

static inline BOOL TreeGetEvent(Object *tree, struct Window *win, struct TreeEvent *ev)
{
    struct tpGetEvent m = {TREEM_GETEVENT, NULL, ev};

    return (BOOL)TreeMethod(tree, win, (Msg)&m);
}

static inline BOOL TreeMove(Object *tree, struct Window *win, struct TreeNode *node,
    struct TreeNode *parent, struct TreeNode *after)
{
    struct tpMove m = {TREEM_MOVE, NULL, node, parent, after};

    return (BOOL)TreeMethod(tree, win, (Msg)&m);
}

static inline uint32 TreeKey(Object *tree, struct Window *win, uint32 code, uint32 qual)
{
    struct tpKey m = {TREEM_KEY, NULL, code, qual};

    return TreeMethod(tree, win, (Msg)&m);
}

static inline void TreeScroll(Object *tree, struct Window *win, int32 rows, int32 pixels)
{
    struct tpScroll m = {TREEM_SCROLL, NULL, rows, pixels};

    TreeMethod(tree, win, (Msg)&m);
}

static inline void TreeSelect(Object *tree, struct Window *win, struct TreeNode *node, uint32 mode)
{
    struct tpSelect m = {TREEM_SELECT, NULL, node, mode};

    TreeMethod(tree, win, (Msg)&m);
}

/* The node after n in display order (children first), shown or not;
   start with TREEA_Root. NULL after the last. */
static inline struct TreeNode *TreeNextNode(struct TreeNode *n)
{
    if (n->tn_First != NULL)
        return n->tn_First;
    for (; n != NULL; n = n->tn_Parent)
        if (n->tn_Next != NULL)
            return n->tn_Next;
    return NULL;
}

/* The selected nodes in display order: prev NULL for the first. Collect
   them before changing the tree (a removed or moved node breaks the walk). */
static inline struct TreeNode *TreeNextSelected(Object *tree, struct TreeNode *prev)
{
    struct TreeNode *n = prev;

    if (n == NULL)
        IIntuition->GetAttr(TREEA_Root, tree, (uint32 *)&n);
    while (n != NULL && (n = TreeNextNode(n)) != NULL && !(n->tn_Flags & TNF_SELECTED))
        ;
    return n;
}

/* The entries a TREEV_DROP moves (or a TREEV_DROPOUT carries), prev NULL for the first: te_Node alone,
   or the dragged selection without the entries inside dragged drawers
   (they go with them). As it was at the drop, whatever was selected
   since. Collect them before moving any. */
static inline struct TreeNode *TreeNextDraggedIn(struct TreeNode *root, uint32 dragid, struct TreeNode *prev)
{
    struct TreeNode *n = prev != NULL ? prev : root, *p;

    while (n != NULL && (n = TreeNextNode(n)) != NULL)
    {
        if (n->tn_DragId != dragid)
            continue;
        for (p = n->tn_Parent; p != NULL && p->tn_DragId != dragid; p = p->tn_Parent)
            ;
        if (p == NULL)
            return n;
    }
    return NULL;
}

static inline struct TreeNode *TreeNextDropped(Object *tree, const struct TreeEvent *ev, struct TreeNode *prev)
{
    struct TreeNode *root = NULL;

    if (ev->te_DragId == 0)
        return prev == NULL ? ev->te_Node : NULL;
    IIntuition->GetAttr(TREEA_Root, tree, (uint32 *)&root);
    return TreeNextDraggedIn(root, ev->te_DragId, prev);
}

/* Safe on Intuition's input task (see TREEM_NODEAT). */
static inline struct TreeNode *TreeNodeAt(Object *tree, int32 x, int32 y, uint32 *where)
{
    struct tpNodeAt m = {TREEM_NODEAT, NULL, x, y, where};

    return (struct TreeNode *)IIntuition->IDoMethodA(tree, (Msg)&m);
}

#ifdef __cplusplus
}
#endif

#endif
