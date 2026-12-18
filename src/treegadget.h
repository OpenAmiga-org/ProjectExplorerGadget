#ifndef TREEGADGET_H
#define TREEGADGET_H

/* treegadget: a private BOOPSI gadget class (subclass of gadgetclass)
   showing a tree of entries, made for iconed's project explorer.

   Making it
     Class *cl = InitTreeGadgetClass();       once, before any object
     Object *tree = NewObject(cl, NULL, GA_ID, 1, GA_RelVerify, TRUE, ...);
     ...
     DisposeObject(tree); FreeTreeGadgetClass();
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
                   TRNA_Style, TRNA_Pen, TRNA_Color (see Label styles).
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
     TREEM_KEY     a raw key from the application's WMHI_RAWKEY: cursor
                   up/down move the selection (shift: a page), left closes
                   or goes to the parent, right opens or goes to the first
                   child, Return/Enter is TREEV_ACTIVATE. Returns the
                   TREEV_ event (TREEV_NONE: the key was not used).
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
     TREEV_SELECT    a click selected TREEA_EventNode
     TREEV_ACTIVATE  double-click, or Return in TREEM_KEY
     TREEV_EXPAND    a drawer was opened for the first time: insert its
                     children now (TREEM_INSERT with it as parent)
     TREEV_OPEN      a loaded drawer was opened
     TREEV_CLOSE     a drawer was closed (a selection inside it moves to
                     the drawer, without a TREEV_SELECT)
     TREEV_DROP      TREEA_EventNode was dragged onto the drawer
                     TREEA_DropTarget (NULL: the root). The tree is not
                     changed: move the files, then TREEM_MOVE.

   Drag and drop
     Dragging an entry onto a drawer entry, or onto the empty space below
     the last entry (the root), highlights the target if the drop is
     allowed. Never allowed: onto itself, into its own children, onto a
     non-drawer, onto the parent it is already in. TREEA_DropHook can
     refuse more: it is called with the tree as object and a struct
     TreeDropMsg as message, on Intuition's input task (same rules as
     TREEM_NODEAT), and returns TRUE to allow. It must call no method of
     the tree.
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
#include <intuition/classes.h>
#include <intuition/gadgetclass.h>
#include <utility/tagitem.h>
#include <proto/intuition.h>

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
};

#define TNF_DRAWER 0x0001         /* can have children */
#define TNF_OPEN   0x0002         /* children shown */
#define TNF_LOADED 0x0004         /* children were asked for */
#define TNF_COLOR  0x0008         /* the label has its own colour, tn_Color */

/* Attributes */
#define TREEA_Dummy       (TAG_USER + 0x7E1000)
#define TREEA_Selected    (TREEA_Dummy + 1)  /* ISG  struct TreeNode * */
#define TREEA_Top         (TREEA_Dummy + 2)  /* .SG  first visible row */
#define TREEA_Event       (TREEA_Dummy + 3)  /* ..GN TREEV_ */
#define TREEA_EventNode   (TREEA_Dummy + 4)  /* ..GN struct TreeNode * */
#define TREEA_DropTarget  (TREEA_Dummy + 5)  /* ..G  struct TreeNode *, NULL: root */
#define TREEA_DropHook    (TREEA_Dummy + 6)  /* IS.  struct Hook * */
#define TREEA_DragDrop    (TREEA_Dummy + 7)  /* IS.  BOOL, default TRUE */
#define TREEA_Root        (TREEA_Dummy + 8)  /* ..G  struct TreeNode * */
#define TREEA_MinRows     (TREEA_Dummy + 9)  /* I..  rows in the minimum size, default 3 */
#define TREEA_MinChars    (TREEA_Dummy + 10) /* I..  characters across, default 10 */
#define TREEA_Quiet       (TREEA_Dummy + 11) /* ISG  BOOL: no drawing (many changes); FALSE redraws */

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

#define TNCOLOR_NONE 0xFFFFFFFF

/* Events */
#define TREEV_NONE     0
#define TREEV_SELECT   1
#define TREEV_ACTIVATE 2
#define TREEV_EXPAND   3
#define TREEV_OPEN     4
#define TREEV_CLOSE    5
#define TREEV_DROP     6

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
};

struct tpGetEvent     /* TREEM_GETEVENT, returns TRUE if one was taken */
{
    uint32 MethodID;
    struct GadgetInfo *tpg_GInfo;
    struct TreeEvent *tpg_Event;
};

struct TreeDropMsg    /* TREEA_DropHook */
{
    struct TreeNode *tdm_Source;
    struct TreeNode *tdm_Target;  /* NULL: the root */
};

Class *InitTreeGadgetClass(void);
void FreeTreeGadgetClass(void);

/* Helpers: win may be NULL before the gadget is in a window. */
static inline uint32 TreeMethod(Object *tree, struct Window *win, Msg msg)
{
    if (win != NULL)
        return IIntuition->DoGadgetMethodA((struct Gadget *)tree, win, NULL, msg);
    return IIntuition->IDoMethodA(tree, msg);
}

template <typename... T>
static inline struct TreeNode *TreeInsert(Object *tree, struct Window *win,
    struct TreeNode *parent, struct TreeNode *after, T... tags)
{
    static_assert(sizeof...(T) % 2 == 0, "tag/value pairs");
    uint32 t[] = {(uint32)tags..., TAG_DONE};
    struct tpInsert m = {TREEM_INSERT, NULL, parent, after, (struct TagItem *)t};

    return (struct TreeNode *)TreeMethod(tree, win, (Msg)&m);
}

template <typename... T>
static inline void TreeSetNode(Object *tree, struct Window *win, struct TreeNode *node, T... tags)
{
    static_assert(sizeof...(T) % 2 == 0, "tag/value pairs");
    uint32 t[] = {(uint32)tags..., TAG_DONE};
    struct tpSetNode m = {TREEM_SETNODE, NULL, node, (struct TagItem *)t};

    TreeMethod(tree, win, (Msg)&m);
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

/* Safe on Intuition's input task (see TREEM_NODEAT). */
static inline struct TreeNode *TreeNodeAt(Object *tree, int32 x, int32 y, uint32 *where)
{
    struct tpNodeAt m = {TREEM_NODEAT, NULL, x, y, where};

    return (struct TreeNode *)IIntuition->IDoMethodA(tree, (Msg)&m);
}

#endif
