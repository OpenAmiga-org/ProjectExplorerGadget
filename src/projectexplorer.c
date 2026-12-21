/*
** File:        projectexplorer.c
** Description: ProjectExplorer gadget class. See projectexplorer.h.
**
** OpenAmiga.org
** This file is part of the OpenAmiga "ProjectExplorerGadget" project.
**
** For more information look at:
** http://openamiga.org/?function=gitproject&name=ProjectExplorerGadget
**
** Public domain: see LICENSE in the release archive.
*/

/* ProjectExplorer: the tree of a project explorer.

   Who runs what: GM_GOACTIVE, GM_HANDLEINPUT, GM_GOINACTIVE and
   GM_HANDLESCROLL run on Intuition's input task. The methods that change
   the tree come from the application's task through DoGadgetMethod() or
   SetGadgetAttrs(), which Intuition keeps apart from the input task, so
   these may allocate; the input methods never do (they only fill in the
   rows array, whose room is made when nodes are inserted). TREEM_NODEAT
   also comes on the input task but is not kept apart from the
   application: while the application task is inside a changing method,
   d->changing is not zero and TREEM_NODEAT answers TREEHIT_BUSY. */

#include <exec/memory.h>
#include <graphics/gfx.h>
#include <graphics/rastport.h>
#include <graphics/text.h>
#include <graphics/rpattr.h>
#include <graphics/view.h>
#include <intuition/intuition.h>
#include <intuition/classes.h>
#include <intuition/classusr.h>
#include <intuition/gadgetclass.h>
#include <intuition/imageclass.h>
#include <intuition/pointerclass.h>
#include <intuition/screens.h>
#include <devices/inputevent.h>
#include <gadgets/scroller.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/utility.h>
#include <proto/diskfont.h>
#include <proto/scroller.h>

#include "projectexplorer.h"

#ifndef NM_WHEEL_UP
#define NM_WHEEL_UP    0x7A
#define NM_WHEEL_DOWN  0x7B
#define NM_WHEEL_LEFT  0x7C
#define NM_WHEEL_RIGHT 0x7D
#endif

#define RAW_UP     0x4C
#define RAW_DOWN   0x4D
#define RAW_RIGHT  0x4E
#define RAW_LEFT   0x4F
#define RAW_RETURN 0x44
#define RAW_ENTER  0x43
#define RAW_ESC    0x45
#define RAW_SPACE  0x40
#define RAW_PGUP   0x48
#define RAW_PGDN   0x49
#define RAW_HOME   0x70
#define RAW_END    0x71

#define DRAG_START 4     /* pixels the pointer moves before a drag starts */
#define IMAGE_GAP  4     /* between an image and the label */
#define TEXT_PAD   4     /* after the label */

enum {STATE_IDLE, STATE_PRESSED};

#define EVENTS 32        /* mouse events kept for TREEM_GETEVENT */

#define BARRIER() __asm__ volatile("" ::: "memory")

struct TreeData
{
    struct TreeNode root;
    struct TreeNode **rows;     /* the visible entries, top to bottom */
    int32 nrows, rowcap, count;
    struct TreeNode *selected;
    int32 top;                  /* first visible row */
    int32 left;                 /* pixels scrolled to the right */
    int32 contentw;             /* width of the visible entries */
    int32 allw;                 /* width of the widest entry, shown or not */

    /* Geometry (window coordinates), set by Layout(). */
    BOOL laidout;
    struct IBox box;            /* the gadget */
    struct IBox inner;          /* inside the frame */
    struct IBox area;           /* the entries */
    struct IBox vbox, hbox;     /* the scrollers */
    BOOL vbar, hbar;
    int16 bl, bt, br, bb;       /* frame borders */
    int16 sbw, sbh;             /* scroller thickness */
    int32 rowh, indent, visrows;
    struct DrawInfo *dri;
    struct Screen *scr;
    BOOL truecolor;             /* RGB colours drawn directly */
    struct Screen *penscr;      /* the screen tn_ColorPen pens are from */

    Object *frame, *vscroll, *hscroll, *activechild;
    struct TextFont *font;      /* used for the entries */
    struct TextFont *widthfont; /* the font tn_TextWidth was measured with */
    BOOL ownfont;
    struct RastPort measure;    /* for TextLength() */

    struct BitMap *buf;         /* one row, drawn off screen */
    int32 bufw, bufh;
    struct Screen *bufscr;
    struct RastPort bufrp;

    /* Input */
    int32 state;
    struct TreeNode *press;
    int32 pressx, pressy;
    BOOL dragging;
    struct TreeNode *drop;      /* the drop target, if dropvalid */
    BOOL droproot, dropvalid;
    struct TreeNode *lastclick;
    uint32 lastsecs, lastmicros;
    int32 ticks;

    uint32 event;
    struct TreeNode *eventnode, *droptarget;
    struct TreeEvent queue[EVENTS];  /* mouse events not yet fetched */
    int32 qhead, qcount;
    struct Hook *drophook;
    BOOL dragdrop, quiet;
    BOOL multi;                 /* TREEA_MultiSelect */
    BOOL insertsel;             /* TRNA_Selected of the node being inserted */
    struct TreeNode *anchor;    /* where Shift ranges start */
    BOOL pendingonly;           /* a click on a selected node: just it, if no drag */
    uint32 dragid, nextdragid;  /* the dragged selection's tn_DragId */
    uint32 dropdragid;          /* that of the drop being reported */
    BOOL dragout;               /* TREEA_DragOut */
    BOOL dragpointer;           /* TREEA_DragPointer */
    struct Window *ptrwin;      /* the window given the drag pointer, until the drag ends */
    int32 dropx, dropy;         /* TREEA_DropX/Y: where the last TREEV_DROPOUT was */
    BOOL candset;               /* the last drop candidate, so that a drop */
    uint32 candwhere;           /* is checked only when the pointer */
    struct TreeNode *cand;      /* reaches another entry */
    int32 minrows, minchars;

    volatile int32 changing;
};

static Class *treeclass = NULL;

/* ---- Nodes ---- */

static void *Alloc(uint32 size)
{
    return IExec->AllocVecTags(size, AVT_Type, MEMF_PRIVATE, AVT_ClearWithValue, 0, TAG_DONE);
}

/* Small helpers instead of the C library, and of utility.library calls
   newer than AmigaOS 4.1 has (Strlen 53.4, ClearMem 51). */
static uint32 StrLen(CONST_STRPTR s)
{
    uint32 n = 0;

    while (s[n] != '\0')
        n++;
    return n;
}

static BOOL StrEqual(CONST_STRPTR a, CONST_STRPTR b)
{
    while (*a != '\0' && *a == *b)
        a++, b++;
    return *a == *b;
}

static void ZeroMem(APTR p, uint32 size)
{
    volatile uint8 *b = (volatile uint8 *)p;   /* not turned into memset() */

    while (size-- > 0)
        *b++ = 0;
}

static STRPTR CopyString(CONST_STRPTR s)
{
    STRPTR c;
    uint32 len;

    if (s == NULL)
        s = "";
    len = StrLen(s) + 1;
    if ((c = (STRPTR)Alloc(len)) != NULL)
        IExec->CopyMem(s, c, len);
    return c;
}

/* Whether node is sub or inside sub. */
static BOOL Inside(struct TreeNode *node, struct TreeNode *sub)
{
    for (; node != NULL; node = node->tn_Parent)
        if (node == sub)
            return TRUE;
    return FALSE;
}

/* Whether every parent of node is open (the node is in the rows). */
static BOOL Shown(struct TreeData *d, struct TreeNode *node)
{
    for (node = node->tn_Parent; node != NULL && node != &d->root; node = node->tn_Parent)
        if (!(node->tn_Flags & TNF_OPEN))
            return FALSE;
    return node != NULL;
}

static void Unlink(struct TreeNode *node)
{
    struct TreeNode *p = node->tn_Parent;

    if (node->tn_Prev != NULL)
        node->tn_Prev->tn_Next = node->tn_Next;
    else
        p->tn_First = node->tn_Next;
    if (node->tn_Next != NULL)
        node->tn_Next->tn_Prev = node->tn_Prev;
    else
        p->tn_Last = node->tn_Prev;
    node->tn_Parent = node->tn_Next = node->tn_Prev = NULL;
}

/* Drawers first, then by label without case. */
static int32 Compare(struct TreeNode *a, struct TreeNode *b)
{
    if ((a->tn_Flags & TNF_DRAWER) != (b->tn_Flags & TNF_DRAWER))
        return (a->tn_Flags & TNF_DRAWER) ? -1 : 1;
    return IUtility->Stricmp(a->tn_Label, b->tn_Label);
}

static void Link(struct TreeNode *node, struct TreeNode *parent, struct TreeNode *after)
{
    struct TreeNode *next;

    if (after == TREE_SORTED)
    {
        for (next = parent->tn_First; next != NULL && Compare(next, node) <= 0; next = next->tn_Next)
            ;
    }
    else if (after == TREE_FIRST)
        next = parent->tn_First;
    else if (after == TREE_LAST || after->tn_Parent != parent)
        next = NULL;
    else
        next = after->tn_Next;
    node->tn_Parent = parent;
    node->tn_Next = next;
    node->tn_Prev = next != NULL ? next->tn_Prev : parent->tn_Last;
    if (node->tn_Prev != NULL)
        node->tn_Prev->tn_Next = node;
    else
        parent->tn_First = node;
    if (next != NULL)
        next->tn_Prev = node;
    else
        parent->tn_Last = node;
}

static void SetDepths(struct TreeNode *node, int16 depth)
{
    struct TreeNode *c;

    node->tn_Depth = depth;
    for (c = node->tn_First; c != NULL; c = c->tn_Next)
        SetDepths(c, depth + 1);
}

/* Colours on a palette screen: a shared pen per coloured node, obtained
   and released only on the application task (ObtainBestPen locks the
   colour map). On a direct-mapped screen the colour is drawn as it is. */
static void ReleaseColor(struct TreeData *d, struct TreeNode *n)
{
    if (n->tn_ColorPen >= 0 && d->penscr != NULL)
        IGraphics->ReleasePen(d->penscr->ViewPort.ColorMap, n->tn_ColorPen);
    n->tn_ColorPen = -1;
}

static void ObtainColor(struct TreeData *d, struct TreeNode *n)
{
    uint32 c = n->tn_Color;

    ReleaseColor(d, n);
    if (!(n->tn_Flags & TNF_COLOR) || d->penscr == NULL ||
        IGraphics->GetBitMapAttr(d->penscr->RastPort.BitMap, BMA_DEPTH) > 8)
        return;
    n->tn_ColorPen = IGraphics->ObtainBestPen(d->penscr->ViewPort.ColorMap,
        ((c >> 16) & 0xFF) * 0x01010101, ((c >> 8) & 0xFF) * 0x01010101, (c & 0xFF) * 0x01010101,
        OBP_Precision, PRECISION_IMAGE, TAG_DONE);
}

static void ColorsFor(struct TreeData *d, struct TreeNode *node, BOOL obtain)
{
    struct TreeNode *c;

    for (c = node->tn_First; c != NULL; c = c->tn_Next)
    {
        if (obtain)
            ObtainColor(d, c);
        else
            ReleaseColor(d, c);
        ColorsFor(d, c, obtain);
    }
}

static void FreeChildren(struct TreeData *d, struct TreeNode *node)
{
    struct TreeNode *c, *next;

    for (c = node->tn_First; c != NULL; c = next)
    {
        next = c->tn_Next;
        FreeChildren(d, c);
        ReleaseColor(d, c);
        IExec->FreeVec(c->tn_Label);
        IExec->FreeVec(c);
        d->count--;
    }
    node->tn_First = node->tn_Last = NULL;
}

/* The pixels an entry takes from the left of the tree. */
static int32 EntryWidth(struct TreeData *d, struct TreeNode *n)
{
    int32 w = (n->tn_Depth + 1) * d->indent + (n->tn_TextWidth > 0 ? n->tn_TextWidth : 0) + TEXT_PAD;

    if (n->tn_Image != NULL)
        w += n->tn_ImageWidth + IMAGE_GAP;
    return w;
}

static void Measure(struct TreeData *d, struct TreeNode *n)
{
    struct TextExtent te;
    uint32 len;

    if (d->font == NULL)
    {
        n->tn_TextWidth = -1;
        return;
    }
    /* With the style: bold and italic are wider. */
    len = StrLen(n->tn_Label);
    IGraphics->SetSoftStyle(&d->measure, n->tn_Style, IGraphics->AskSoftStyle(&d->measure));
    IGraphics->TextExtent(&d->measure, n->tn_Label, len, &te);
    IGraphics->SetSoftStyle(&d->measure, 0, IGraphics->AskSoftStyle(&d->measure));
    n->tn_TextWidth = te.te_Extent.MaxX + 1 > te.te_Width ? te.te_Extent.MaxX + 1 : te.te_Width;
}

/* Measures the labels again (a new font) and finds the widest entry.
   Application task only (it may be called often: no allocation though). */
static void MeasureAll(struct TreeData *d, struct TreeNode *node, BOOL remeasure)
{
    struct TreeNode *c;
    int32 w;

    for (c = node->tn_First; c != NULL; c = c->tn_Next)
    {
        if (remeasure || c->tn_TextWidth < 0)
            Measure(d, c);
        if ((w = EntryWidth(d, c)) > d->allw)
            d->allw = w;
        MeasureAll(d, c, remeasure);
    }
}

static void UseFont(struct TreeData *d, struct TextFont *font)
{
    if (font == NULL || font == d->widthfont)
        return;
    d->font = d->widthfont = font;
    IGraphics->SetFont(&d->measure, font);
    d->rowh = font->tf_YSize + 2;
    d->indent = d->rowh;
    d->allw = 0;
    MeasureAll(d, &d->root, TRUE);
}

/* Fills in the rows from the open drawers. No allocation: the room
   is made for every node. Any task. */
static void RebuildRows(struct TreeData *d)
{
    struct TreeNode *n = d->root.tn_First;
    int32 w;

    d->nrows = 0;
    d->contentw = 0;
    while (n != NULL && d->nrows < d->rowcap)
    {
        d->rows[d->nrows++] = n;
        if ((w = EntryWidth(d, n)) > d->contentw)
            d->contentw = w;
        if ((n->tn_Flags & TNF_OPEN) && n->tn_First != NULL)
            n = n->tn_First;
        else
        {
            while (n != NULL && n->tn_Next == NULL)
                n = n->tn_Parent == &d->root ? NULL : n->tn_Parent;
            if (n != NULL)
                n = n->tn_Next;
        }
    }
}

static int32 RowOf(struct TreeData *d, struct TreeNode *node)
{
    int32 i;

    for (i = 0; i < d->nrows; i++)
        if (d->rows[i] == node)
            return i;
    return -1;
}

/* ---- Geometry ---- */

static void SetScroller(Object *s, struct IBox *b, int32 top, int32 total, int32 visible)
{
    IIntuition->SetAttrs(s, GA_Left, b->Left, GA_Top, b->Top, GA_Width, b->Width, GA_Height, b->Height,
        SCROLLER_Total, total, SCROLLER_Visible, visible, SCROLLER_Top, top, TAG_DONE);
}

/* Which scrollers show, the list area, the limits of top and left.
   Any task: no allocation. */
static void Fit(struct TreeData *d)
{
    int32 aw = d->inner.Width, ah = d->inner.Height, i, top, left;
    BOOL v = FALSE, h = FALSE;

    for (i = 0; i < 2; i++)
    {
        v = d->nrows * d->rowh > ah;
        aw = d->inner.Width - (v ? d->sbw : 0);
        h = d->contentw > aw;
        ah = d->inner.Height - (h ? d->sbh : 0);
    }
    if (v && aw < d->sbw)        /* no room: no bar */
        v = FALSE, aw = d->inner.Width;
    if (h && ah < d->sbh)
        h = FALSE, ah = d->inner.Height;
    if (aw < 0)
        aw = 0;
    if (ah < 0)
        ah = 0;
    d->vbar = v;
    d->hbar = h;
    d->area.Left = d->inner.Left;
    d->area.Top = d->inner.Top;
    d->area.Width = aw;
    d->area.Height = ah;
    d->visrows = d->rowh > 0 ? ah / d->rowh : 0;
    top = d->top;
    if (top > d->nrows - d->visrows)
        top = d->nrows - d->visrows;
    if (top < 0)
        top = 0;
    d->top = top;
    left = d->left;
    if (left > d->contentw - aw)
        left = d->contentw - aw;
    if (left < 0)
        left = 0;
    d->left = left;
    d->vbox.Left = d->inner.Left + aw;
    d->vbox.Top = d->inner.Top;
    d->vbox.Width = d->sbw;
    d->vbox.Height = ah;
    d->hbox.Left = d->inner.Left;
    d->hbox.Top = d->inner.Top + ah;
    d->hbox.Width = aw;
    d->hbox.Height = d->sbh;
    if (v)
        SetScroller(d->vscroll, &d->vbox, d->top, d->nrows, d->visrows > 0 ? d->visrows : 1);
    if (h)
        SetScroller(d->hscroll, &d->hbox, d->left, d->contentw, aw > 0 ? aw : 1);
}

/* The off-screen row: as wide as the widest entry can make the tree.
   Application task only. */
static void EnsureBuffer(struct TreeData *d)
{
    int32 w = d->allw > d->inner.Width ? d->allw : d->inner.Width;

    /* At least the screen's width, so that a wider window needs none. */
    if (d->scr != NULL && w < d->scr->Width)
        w = d->scr->Width;
    if (d->scr == NULL || d->font == NULL || w <= 0)
        return;
    if (d->buf != NULL && d->bufw >= w && d->bufh == d->rowh && d->bufscr == d->scr)
    {
        if (d->bufrp.Font != d->font)
            IGraphics->SetFont(&d->bufrp, d->font);
        return;
    }
    if (d->buf != NULL)
    {
        IGraphics->WaitBlit();
        IGraphics->FreeBitMap(d->buf);
        d->buf = NULL;
    }
    w += 128;
    d->buf = IGraphics->AllocBitMap(w, d->rowh,
        IGraphics->GetBitMapAttr(d->scr->RastPort.BitMap, BMA_DEPTH), 0, d->scr->RastPort.BitMap);
    if (d->buf == NULL)
        return;
    d->bufw = w;
    d->bufh = d->rowh;
    d->bufscr = d->scr;
    IGraphics->InitRastPort(&d->bufrp);
    d->bufrp.BitMap = d->buf;
    IGraphics->SetFont(&d->bufrp, d->font);
}

static void GadgetBox(struct Gadget *g, struct GadgetInfo *gi, struct IBox *b)
{
    b->Left = g->LeftEdge;
    b->Top = g->TopEdge;
    b->Width = g->Width;
    b->Height = g->Height;
    if (gi == NULL)
        return;
    if (g->Flags & GFLG_RELRIGHT)
        b->Left += gi->gi_Domain.Width - 1;
    if (g->Flags & GFLG_RELBOTTOM)
        b->Top += gi->gi_Domain.Height - 1;
    if (g->Flags & GFLG_RELWIDTH)
        b->Width += gi->gi_Domain.Width;
    if (g->Flags & GFLG_RELHEIGHT)
        b->Height += gi->gi_Domain.Height;
}

static int16 ScrollerSize(struct TreeData *d, Object *s, struct GadgetInfo *gi, BOOL vert)
{
    struct gpDomain m;
    int32 v;

    ZeroMem(&m, sizeof(m));
    m.MethodID = GM_DOMAIN;
    m.gpd_GInfo = gi;
    m.gpd_RPort = &d->measure;
    m.gpd_Which = GDOMAIN_MINIMUM;
    IIntuition->IDoMethodA(s, (Msg)&m);
    v = vert ? m.gpd_Domain.Width : m.gpd_Domain.Height;
    return v >= 8 && v <= 64 ? v : 16;
}

static BOOL OnInputTask(void)
{
    struct Task *t = IExec->FindTask(NULL);

    return t->tc_Node.ln_Name != NULL && StrEqual(t->tc_Node.ln_Name, "input.device");
}

/* Everything from the gadget's box. alloc: not on input.device. */
static void Layout(struct TreeData *d, struct Gadget *g, struct GadgetInfo *gi, BOOL alloc)
{
    struct IBox content = {0, 0, 100, 100}, frame = {0, 0, 100, 100};
    struct impFrameBox fm = {IM_FRAMEBOX, &content, &frame, NULL, 0};

    if (gi == NULL || gi->gi_DrInfo == NULL)
        return;
    GadgetBox(g, gi, &d->box);
    if (gi->gi_DrInfo != d->dri)
    {
        d->dri = gi->gi_DrInfo;
        fm.imp_DrInfo = d->dri;
        IIntuition->IDoMethodA(d->frame, (Msg)&fm);
        d->bl = -frame.Left;
        d->bt = -frame.Top;
        d->br = frame.Width - 100 - d->bl;
        d->bb = frame.Height - 100 - d->bt;
    }
    d->scr = gi->gi_Screen;
    d->truecolor = IGraphics->GetBitMapAttr(d->scr->RastPort.BitMap, BMA_DEPTH) > 8;
    if (alloc && d->scr != d->penscr)
    {
        /* Pens of this screen (those of the old one go back: the
           application frees them with TREEM_FREEPENS before that screen
           can close, which sets penscr to NULL). */
        ColorsFor(d, &d->root, FALSE);
        d->penscr = d->scr;
        ColorsFor(d, &d->root, TRUE);
    }
    if (!d->ownfont)
        UseFont(d, d->dri->dri_Font);
    if (alloc || d->sbw == 0)
    {
        d->sbw = ScrollerSize(d, d->vscroll, gi, TRUE);
        d->sbh = ScrollerSize(d, d->hscroll, gi, FALSE);
    }
    IIntuition->SetAttrs(d->frame, IA_Width, d->box.Width, IA_Height, d->box.Height, TAG_DONE);
    d->inner.Left = d->box.Left + d->bl;
    d->inner.Top = d->box.Top + d->bt;
    d->inner.Width = d->box.Width - d->bl - d->br;
    d->inner.Height = d->box.Height - d->bt - d->bb;
    RebuildRows(d);
    /* No GM_LAYOUT to the scrollers: on the guest it moved them to the
       window's corner; GA_Left etc. from Fit() are what they go by. */
    Fit(d);
    if (alloc)
        EnsureBuffer(d);
    d->laidout = d->font != NULL;
}

/* ---- Drawing ---- */

static void Fill(struct RastPort *rp, uint16 pen, int32 x0, int32 y0, int32 x1, int32 y1)
{
    if (x1 < x0 || y1 < y0)
        return;
    IGraphics->SetAPen(rp, pen);
    IGraphics->RectFill(rp, x0, y0, x1, y1);
}

static void Outline(struct RastPort *rp, uint16 pen, int32 x0, int32 y0, int32 x1, int32 y1)
{
    int32 t = (x1 - x0 >= 6 && y1 - y0 >= 6) ? 2 : 1;

    Fill(rp, pen, x0, y0, x1, y0 + t - 1);
    Fill(rp, pen, x0, y1 - t + 1, x1, y1);
    Fill(rp, pen, x0, y0, x0 + t - 1, y1);
    Fill(rp, pen, x1 - t + 1, y0, x1, y1);
}

/* The open/close mark in the square at x, y. */
static void Mark(struct TreeData *d, struct RastPort *rp, uint16 pen, int32 x, int32 y, BOOL open)
{
    int32 hs = (d->rowh - 2) / 4, cx = x + d->indent / 2, cy = y + d->rowh / 2, i, s;

    if (hs < 2)
        hs = 2;
    IGraphics->SetAPen(rp, pen);
    if (open)
    {
        s = cy - hs / 2;
        for (i = 0; i <= hs; i++)
            IGraphics->RectFill(rp, cx - (hs - i), s + i, cx + (hs - i), s + i);
    }
    else
    {
        s = cx - hs / 2;
        for (i = 0; i <= hs; i++)
            IGraphics->RectFill(rp, s + i, cy - (hs - i), s + i, cy + (hs - i));
    }
}

static BOOL HasMark(struct TreeNode *n)
{
    return (n->tn_Flags & TNF_DRAWER) && (!(n->tn_Flags & TNF_LOADED) || n->tn_First != NULL);
}

/* One entry into rp: the tree's left edge at ox, the row's top at oy.
   The background is filled from fillx0 to fillx1; nothing is drawn
   left of clipl or right of clipr (a part that would cross is left out,
   text is cut at the right). */
static void DrawEntry(struct TreeData *d, struct RastPort *rp, struct TreeNode *n,
    int32 ox, int32 oy, int32 fillx0, int32 fillx1, int32 clipl, int32 clipr)
{
    uint16 *pens = d->dri->dri_Pens;
    BOOL sel = (n->tn_Flags & TNF_SELECTED) != 0;
    uint16 bg = pens[sel ? FILLPEN : BACKGROUNDPEN], fg = pens[sel ? FILLTEXTPEN : TEXTPEN];
    int32 x = ox + n->tn_Depth * d->indent, len, room;
    struct TextExtent te;
    BOOL rgb = FALSE;

    Fill(rp, bg, fillx0, oy, fillx1, oy + d->rowh - 1);
    if (HasMark(n) && x >= clipl && x + d->indent - 1 <= clipr)
        Mark(d, rp, fg, x, oy, (n->tn_Flags & TNF_OPEN) != 0);
    x += d->indent;
    if (n->tn_Image != NULL)
    {
        if (n->tn_ImageHeight <= d->rowh && x >= clipl && x + n->tn_ImageWidth - 1 <= clipr)
            IIntuition->DrawImageState(rp, (struct Image *)n->tn_Image, x,
                oy + (d->rowh - n->tn_ImageHeight) / 2, sel ? IDS_SELECTED : IDS_NORMAL, d->dri);
        x += n->tn_ImageWidth + IMAGE_GAP;
    }
    if (x < clipl || x > clipr || (len = StrLen(n->tn_Label)) == 0)
        return;
    room = clipr - x + 1;
    /* The label's own colour and style; the selection keeps its text pen
       so that the label stays readable. */
    IGraphics->SetAPen(rp, fg);
    if (!sel && (n->tn_Flags & TNF_COLOR) && d->truecolor)
    {
        IGraphics->SetRPAttrs(rp, RPTAG_APenColor, 0xFF000000 | n->tn_Color, TAG_DONE);
        rgb = TRUE;
    }
    else if (!sel && (n->tn_Flags & TNF_COLOR) && !d->truecolor && n->tn_ColorPen >= 0 && d->penscr == d->scr)
        IGraphics->SetAPen(rp, n->tn_ColorPen);
    else if (!sel && n->tn_Pen >= 0 && n->tn_Pen < d->dri->dri_NumPens)
        IGraphics->SetAPen(rp, pens[n->tn_Pen]);
    if (n->tn_Style != 0)
        IGraphics->SetSoftStyle(rp, n->tn_Style, IGraphics->AskSoftStyle(rp));
    if (n->tn_TextWidth < 0 || n->tn_TextWidth > room)
        len = IGraphics->TextFit(rp, n->tn_Label, len, &te, NULL, 1, room, d->rowh);
    if (len > 0)
    {
        IGraphics->SetDrMd(rp, JAM1);
        IGraphics->Move(rp, x, oy + 1 + rp->TxBaseline);
        IGraphics->Text(rp, n->tn_Label, len);
    }
    if (n->tn_Style != 0)
        IGraphics->SetSoftStyle(rp, 0, IGraphics->AskSoftStyle(rp));
    if (rgb)
    {
        /* Back to pens for what is drawn next. */
        IGraphics->SetAPen(rp, fg);
        rp->Flags &= ~RPF_USE_FGCOLOR;
    }
}

static BOOL BufferUsable(struct TreeData *d)
{
    return d->buf != NULL && d->bufh == d->rowh && d->bufw >= d->left + d->area.Width &&
        d->bufscr == d->scr && d->bufrp.Font == d->font;
}

/* Row r of the rows, if it is in view. */
static void DrawRow(struct TreeData *d, struct RastPort *rp, int32 r)
{
    int32 y, x0 = d->area.Left, x1 = d->area.Left + d->area.Width - 1;
    struct TreeNode *n;
    uint16 *pens = d->dri->dri_Pens;
    BOOL target;

    if (r < d->top || r >= d->top + d->visrows || r >= d->nrows || d->area.Width <= 0)
        return;
    n = d->rows[r];
    y = d->area.Top + (r - d->top) * d->rowh;
    target = d->dragging && d->dropvalid && !d->droproot && d->drop == n;
    if (BufferUsable(d))
    {
        /* Text stops short of the bitmap's end: glyphs may hang over. */
        DrawEntry(d, &d->bufrp, n, 0, 0, d->left, d->left + d->area.Width - 1, 0, d->bufw - 1 - 16);
        if (target)
            Outline(&d->bufrp, pens[(n->tn_Flags & TNF_SELECTED) ? TEXTPEN : FILLPEN],
                d->left, 0, d->left + d->area.Width - 1, d->rowh - 1);
        IGraphics->BltBitMapRastPort(d->buf, d->left, 0, rp, x0, y, d->area.Width, d->rowh, 0xC0);
    }
    else
    {
        IGraphics->SetFont(rp, d->font);
        DrawEntry(d, rp, n, x0 - d->left, y, x0, x1, x0, x1);
        if (target)
            Outline(rp, pens[(n->tn_Flags & TNF_SELECTED) ? TEXTPEN : FILLPEN], x0, y, x1, y + d->rowh - 1);
    }
}

/* The entries, the space below them and the drop highlight of the root. */
static void DrawList(struct TreeData *d, struct RastPort *rp)
{
    int32 r, y;
    uint16 *pens = d->dri->dri_Pens;

    if (d->area.Width <= 0 || d->area.Height <= 0)
        return;
    for (r = d->top; r < d->top + d->visrows && r < d->nrows; r++)
        DrawRow(d, rp, r);
    y = d->area.Top + (r - d->top) * d->rowh;
    Fill(rp, pens[BACKGROUNDPEN], d->area.Left, y, d->area.Left + d->area.Width - 1, d->area.Top + d->area.Height - 1);
    if (d->dragging && d->dropvalid && d->droproot)
        Outline(rp, pens[FILLPEN], d->area.Left, d->area.Top,
            d->area.Left + d->area.Width - 1, d->area.Top + d->area.Height - 1);
}

static void DrawScrollers(struct TreeData *d, struct GadgetInfo *gi, struct RastPort *rp)
{
    struct gpRender m = {GM_RENDER, gi, rp, GREDRAW_REDRAW};

    if (d->vbar && d->vbox.Width > 0 && d->vbox.Height > 0)
        IIntuition->IDoMethodA(d->vscroll, (Msg)&m);
    if (d->hbar && d->hbox.Width > 0 && d->hbox.Height > 0)
        IIntuition->IDoMethodA(d->hscroll, (Msg)&m);
    if (d->vbar && d->hbar)
        Fill(rp, d->dri->dri_Pens[BACKGROUNDPEN], d->vbox.Left, d->hbox.Top,
            d->vbox.Left + d->vbox.Width - 1, d->hbox.Top + d->hbox.Height - 1);
}

static void DrawAll(struct TreeData *d, struct GadgetInfo *gi, struct RastPort *rp)
{
    IIntuition->DrawImageState(rp, (struct Image *)d->frame, d->box.Left, d->box.Top, IDS_NORMAL, d->dri);
    DrawList(d, rp);
    DrawScrollers(d, gi, rp);
}

enum {DRAW_ALL, DRAW_LIST, DRAW_LISTSCROLL};

static void Redraw(struct TreeData *d, struct GadgetInfo *gi, int what)
{
    struct RastPort *rp;

    if (gi == NULL || !d->laidout || d->quiet || d->dri == NULL)
        return;
    if ((rp = IIntuition->ObtainGIRPort(gi)) == NULL)
        return;
    if (what == DRAW_ALL)
        DrawAll(d, gi, rp);
    else
    {
        DrawList(d, rp);
        if (what == DRAW_LISTSCROLL)
            DrawScrollers(d, gi, rp);
    }
    IIntuition->ReleaseGIRPort(rp);
}

/* After the rows changed: what shows where. Any task. */
static void Changed(struct TreeData *d, struct GadgetInfo *gi)
{
    BOOL v = d->vbar, h = d->hbar;

    RebuildRows(d);
    d->candset = FALSE;
    if (!d->laidout)
        return;
    Fit(d);
    Redraw(d, gi, v != d->vbar || h != d->hbar ? DRAW_ALL : DRAW_LISTSCROLL);
}

/* After nodes were added or changed: on the application task. */
static void Grown(struct TreeData *d, struct GadgetInfo *gi)
{
    d->allw = 0;
    MeasureAll(d, &d->root, FALSE);
    if (d->laidout)
        EnsureBuffer(d);
    Changed(d, gi);
}

/* ---- Actions ---- */

static void ScrollTo(struct TreeData *d, struct GadgetInfo *gi, int32 top, int32 left)
{
    int32 ot = d->top, ol = d->left;

    if (top < 0)
        top = 0;
    if (left < 0)
        left = 0;
    if (!d->laidout)
    {
        d->top = top;
        d->left = left;
        return;
    }
    if (top > d->nrows - d->visrows)
        top = d->nrows - d->visrows > 0 ? d->nrows - d->visrows : 0;
    d->top = top;
    d->left = left;
    Fit(d);
    if (d->top != ot || d->left != ol)
        Redraw(d, gi, DRAW_LISTSCROLL);
}

static void ShowRow(struct TreeData *d, struct GadgetInfo *gi, int32 r)
{
    int32 top = d->top;

    if (r < 0)
        return;
    if (r < top)
        top = r;
    else if (d->visrows > 0 && r >= top + d->visrows)
        top = r - d->visrows + 1;
    ScrollTo(d, gi, top, d->left);
}

/* ---- Selection (any task: no allocation) ---- */

/* Takes the nodes inside node out of the selection; whether any was in. */
static BOOL ClearInside(struct TreeNode *node)
{
    struct TreeNode *c = node->tn_First;
    BOOL any = FALSE;

    /* Without recursion: the input task's stack is small. */
    while (c != NULL)
    {
        if (c->tn_Flags & TNF_SELECTED)
            any = TRUE;
        c->tn_Flags &= ~TNF_SELECTED;
        if (c->tn_First != NULL)
        {
            c = c->tn_First;
            continue;
        }
        while (c != node && c->tn_Next == NULL)
            c = c->tn_Parent;
        c = c != node ? c->tn_Next : NULL;
    }
    return any;
}

static uint32 CountSelected(struct TreeData *d)
{
    struct TreeNode *n = &d->root;
    uint32 count = 0;

    while ((n = TreeNextNode(n)) != NULL)
        if (n->tn_Flags & TNF_SELECTED)
            count++;
    return count;
}

/* Just n (NULL: none); it becomes current and the anchor. */
static void SelectOnly(struct TreeData *d, struct GadgetInfo *gi, struct TreeNode *n)
{
    struct TreeNode *old = d->selected;
    struct RastPort *rp;

    d->pendingonly = FALSE;
    if (d->multi)
    {
        ClearInside(&d->root);
        if (n != NULL)
            n->tn_Flags |= TNF_SELECTED;
        d->selected = d->anchor = n;
        Redraw(d, gi, DRAW_LIST);
        return;
    }
    /* Single selection: only the current node has TNF_SELECTED. */
    if (old != NULL)
        old->tn_Flags &= ~TNF_SELECTED;
    if (n != NULL)
        n->tn_Flags |= TNF_SELECTED;
    d->selected = d->anchor = n;
    if (n == old || gi == NULL || !d->laidout || d->quiet || d->dri == NULL ||
        (rp = IIntuition->ObtainGIRPort(gi)) == NULL)
        return;
    if (old != NULL)
        DrawRow(d, rp, RowOf(d, old));
    if (n != NULL)
        DrawRow(d, rp, RowOf(d, n));
    IIntuition->ReleaseGIRPort(rp);
}

/* Adds, takes out or toggles n (multi-select); add and toggle make it current. */
static void SelectOne(struct TreeData *d, struct GadgetInfo *gi, struct TreeNode *n, uint32 mode)
{
    if (n == NULL)
        return;
    if (!d->multi)
    {
        if (mode == TREESEL_REMOVE || (mode == TREESEL_TOGGLE && (n->tn_Flags & TNF_SELECTED)))
        {
            if (n == d->selected)
                SelectOnly(d, gi, NULL);
        }
        else
            SelectOnly(d, gi, n);
        return;
    }
    if (mode == TREESEL_TOGGLE)
        mode = (n->tn_Flags & TNF_SELECTED) ? TREESEL_REMOVE : TREESEL_ADD;
    if (mode == TREESEL_ADD && !Shown(d, n))
        return;
    if (mode == TREESEL_ADD)
    {
        n->tn_Flags |= TNF_SELECTED;
        d->selected = d->anchor = n;
    }
    else
        n->tn_Flags &= ~TNF_SELECTED;
    d->pendingonly = FALSE;
    Redraw(d, gi, DRAW_LIST);
}

/* The shown rows from a to b; add: to what is selected. */
static void SelectRange(struct TreeData *d, struct GadgetInfo *gi, struct TreeNode *a, struct TreeNode *b, BOOL add)
{
    int32 ra = RowOf(d, a), rb = RowOf(d, b), r;

    d->pendingonly = FALSE;
    if (!add)
        ClearInside(&d->root);
    if (ra < 0)
        ra = rb;
    if (ra > rb)
        r = ra, ra = rb, rb = r;
    for (r = ra; r >= 0 && r <= rb && r < d->nrows; r++)
        d->rows[r]->tn_Flags |= TNF_SELECTED;
    d->selected = b;
    Redraw(d, gi, DRAW_LIST);
}

/* TRNA_Selected: drawn by the caller (Changed or Grown redraw the list).
   A hidden node is not selected (see HiddenOut). */
static void SetSelectedFlag(struct TreeData *d, struct TreeNode *n, BOOL on)
{
    if (on && Shown(d, n))
    {
        if (!d->multi)
        {
            if (d->selected != NULL)
                d->selected->tn_Flags &= ~TNF_SELECTED;
            d->selected = n;
        }
        else if (d->selected == NULL || !(d->selected->tn_Flags & TNF_SELECTED))
            d->selected = n;
        n->tn_Flags |= TNF_SELECTED;
        if (d->anchor == NULL)
            d->anchor = n;
    }
    else if (!on)
    {
        n->tn_Flags &= ~TNF_SELECTED;
        if (!d->multi && d->selected == n)
            d->selected = NULL;
    }
}

/* A node put inside a closed drawer leaves the selection, so that no
   hidden node is acted on. */
static void HiddenOut(struct TreeData *d, struct TreeNode *n)
{
    if (Shown(d, n))
        return;
    n->tn_Flags &= ~TNF_SELECTED;
    ClearInside(n);
    if (d->selected != NULL && Inside(d->selected, n))
        d->selected = NULL;
    if (d->anchor != NULL && Inside(d->anchor, n))
        d->anchor = NULL;
}

/* A drawer closes: the selection inside it goes to the drawer. */
static void SelectionOut(struct TreeData *d, struct TreeNode *n)
{
    BOOL current = d->selected != NULL && d->selected != n && Inside(d->selected, n) &&
        (d->selected->tn_Flags & TNF_SELECTED);

    if (ClearInside(n) || current)
        n->tn_Flags |= TNF_SELECTED;
    if (d->selected != NULL && d->selected != n && Inside(d->selected, n))
        d->selected = n;
    if (d->anchor != NULL && d->anchor != n && Inside(d->anchor, n))
        d->anchor = n;
}

/* Opens or closes a drawer; returns the event. Any task. */
static uint32 Toggle(struct TreeData *d, struct GadgetInfo *gi, struct TreeNode *n)
{
    uint32 ev;

    if (n->tn_Flags & TNF_OPEN)
    {
        n->tn_Flags &= ~TNF_OPEN;
        SelectionOut(d, n);
        ev = TREEV_CLOSE;
    }
    else
    {
        n->tn_Flags |= TNF_OPEN;
        ev = (n->tn_Flags & TNF_LOADED) ? TREEV_OPEN : TREEV_EXPAND;
        n->tn_Flags |= TNF_LOADED;
    }
    Changed(d, gi);
    return ev;
}

static BOOL AllowDrop(Object *o, struct TreeData *d, struct TreeNode *src, struct TreeNode *tgt)
{
    struct TreeDropMsg m;
    struct TreeNode *n, *dest = tgt != NULL ? tgt : &d->root;
    BOOL moves = FALSE;

    if (src == NULL || tgt == src || !d->dragdrop)
        return FALSE;
    if (tgt != NULL && (!(tgt->tn_Flags & TNF_DRAWER) || Inside(tgt, src)))
        return FALSE;
    if (d->dragid == 0)
        moves = src->tn_Parent != dest;
    else
    {
        /* The selection: no target in it or inside it, and one at least
           that is not in the target already. */
        for (n = TreeNextNode(&d->root); n != NULL; n = TreeNextNode(n))
            if (n->tn_DragId == d->dragid)
            {
                struct TreeNode *p;

                if (tgt != NULL && Inside(tgt, n))
                    return FALSE;
                /* Only the entries a drop moves (TreeNextDropped()). */
                for (p = n->tn_Parent; p != NULL && p->tn_DragId != d->dragid; p = p->tn_Parent)
                    ;
                if (p == NULL && n->tn_Parent != dest)
                    moves = TRUE;
            }
    }
    if (!moves)
        return FALSE;
    if (d->drophook == NULL)
        return TRUE;
    m.tdm_Source = src;
    m.tdm_Target = tgt;
    m.tdm_DragId = d->dragid;
    m.tdm_Root = &d->root;
    return IUtility->CallHookPkt(d->drophook, o, &m) != 0;
}

/* Where window point x, y is. Any task, no allocation. */
static struct TreeNode *HitRow(struct TreeData *d, int32 x, int32 y, uint32 *where)
{
    int32 r;

    *where = TREEHIT_OUTSIDE;
    if (!d->laidout || d->rowh <= 0 || x < d->area.Left || x >= d->area.Left + d->area.Width ||
        y < d->area.Top || y >= d->area.Top + d->area.Height)
        return NULL;
    r = (y - d->area.Top) / d->rowh;
    if (r < d->visrows && d->top + r >= 0 && d->top + r < d->nrows && d->top + r < d->rowcap)
    {
        *where = TREEHIT_NODE;
        return d->rows[d->top + r];
    }
    *where = TREEHIT_ROOT;
    return NULL;
}

static void UpdateDrop(Object *o, struct TreeData *d, struct GadgetInfo *gi, int32 x, int32 y)
{
    struct TreeNode *n, *drop = NULL;
    uint32 where;
    BOOL valid = FALSE, root = FALSE;

    n = HitRow(d, x, y, &where);
    if (d->candset && where == d->candwhere && n == d->cand)
        return;
    d->candset = TRUE;
    d->candwhere = where;
    d->cand = n;
    if (where == TREEHIT_NODE)
        valid = AllowDrop(o, d, d->press, drop = n);
    else if (where == TREEHIT_ROOT)
        valid = AllowDrop(o, d, d->press, NULL), root = TRUE;
    if (!valid)
        drop = NULL, root = FALSE;
    if (valid == d->dropvalid && drop == d->drop && root == d->droproot)
        return;
    d->dropvalid = valid;
    d->drop = drop;
    d->droproot = root;
    Redraw(d, gi, DRAW_LIST);
}

static void StartDrag(struct TreeData *d, struct GadgetInfo *gi)
{
    struct TreeNode *n;

    d->dragging = TRUE;
    /* The drag-and-drop pointer while it lasts (Intuition runs this on
       its input handler, where this call is done at once). */
    if (d->dragpointer && gi != NULL && gi->gi_Window != NULL)
    {
        d->ptrwin = gi->gi_Window;
        IIntuition->SetWindowPointer(d->ptrwin, WA_PointerType, POINTERTYPE_DRAGANDDROP, TAG_DONE);
    }
    if (d->multi && (d->press->tn_Flags & TNF_SELECTED))
    {
        /* The whole selection goes: marked with a new id. */
        if (++d->nextdragid == 0)
            d->nextdragid = 1;
        d->dragid = d->nextdragid;
        for (n = TreeNextNode(&d->root); n != NULL; n = TreeNextNode(n))
            if (n->tn_Flags & TNF_SELECTED)
                n->tn_DragId = d->dragid;
    }
}

static void EndDrag(struct TreeData *d, struct GadgetInfo *gi)
{
    BOOL shown = d->dragging && d->dropvalid;

    if (d->ptrwin != NULL)
    {
        /* Back to the window's default pointer. */
        IIntuition->SetWindowPointer(d->ptrwin, TAG_DONE);
        d->ptrwin = NULL;
    }

    d->state = STATE_IDLE;
    d->dragging = FALSE;
    d->dropvalid = d->droproot = FALSE;
    d->drop = NULL;
    d->press = NULL;
    d->dragid = 0;
    d->candset = FALSE;
    d->pendingonly = FALSE;
    if (shown)
        Redraw(d, gi, DRAW_LIST);
}

/* Ends the gadget's activation with an event. */
static uint32 Report(Class *cl, Object *o, struct gpInput *msg, uint32 ev, struct TreeNode *n)
{
    struct TreeData *d = (struct TreeData *)INST_DATA(cl, o);
    struct TagItem tags[] =
    {
        {GA_ID, ((struct Gadget *)o)->GadgetID},
        {TREEA_Event, ev},
        {TREEA_EventNode, (uint32)n},
        {TAG_DONE, 0}
    };

    struct TreeEvent *e;

    d->event = ev;
    d->eventnode = n;
    if (ev == TREEV_NONE)
        return GMR_NOREUSE;
    /* Queued, so that a slow application loses none (the oldest goes
       when full). The application takes them with TREEM_GETEVENT. */
    if (d->qcount == EVENTS)
    {
        d->qhead = (d->qhead + 1) % EVENTS;
        d->qcount--;
    }
    e = &d->queue[(d->qhead + d->qcount++) % EVENTS];
    e->te_Event = ev;
    e->te_Node = n;
    e->te_Target = ev == TREEV_DROP ? d->droptarget : NULL;
    e->te_DragId = ev == TREEV_DROP || ev == TREEV_DROPOUT ? d->dropdragid : 0;
    e->te_X = ev == TREEV_DROPOUT ? d->dropx : 0;
    e->te_Y = ev == TREEV_DROPOUT ? d->dropy : 0;
    IIntuition->IDoSuperMethod(cl, o, OM_NOTIFY, tags, msg->gpi_GInfo, 0);
    *msg->gpi_Termination = ev;
    return GMR_NOREUSE | GMR_VERIFY;
}

/* Hands mouse input to a scroller, its coordinates made its own. */
static uint32 ToChild(struct TreeData *d, Object *child, struct gpInput *msg, uint32 method)
{
    struct gpInput m = *msg;
    struct IBox *cb = child == d->vscroll ? &d->vbox : &d->hbox;
    int32 top = 0;
    uint32 r;

    m.MethodID = method;
    m.gpi_Mouse.X = msg->gpi_Mouse.X + d->box.Left - cb->Left;
    m.gpi_Mouse.Y = msg->gpi_Mouse.Y + d->box.Top - cb->Top;
    r = IIntuition->IDoMethodA(child, (Msg)&m);
    IIntuition->GetAttr(SCROLLER_Top, child, (uint32 *)&top);
    if (child == d->vscroll && top != d->top)
    {
        d->top = top;
        Fit(d);
        Redraw(d, msg->gpi_GInfo, DRAW_LIST);
    }
    else if (child == d->hscroll && top != d->left)
    {
        d->left = top;
        Fit(d);
        Redraw(d, msg->gpi_GInfo, DRAW_LIST);
    }
    return r & ~GMR_VERIFY;
}

static BOOL InBox(struct IBox *b, int32 x, int32 y)
{
    return x >= b->Left && x < b->Left + b->Width && y >= b->Top && y < b->Top + b->Height;
}

/* ---- Input methods (Intuition's input task) ---- */

static uint32 GoActive(Class *cl, Object *o, struct gpInput *msg)
{
    struct TreeData *d = (struct TreeData *)INST_DATA(cl, o);
    struct InputEvent *ie = msg->gpi_IEvent;
    struct TreeNode *n;
    uint32 where, r;
    int32 x, y, mx;

    d->activechild = NULL;
    if (ie == NULL || !d->laidout || (((struct Gadget *)o)->Flags & GFLG_DISABLED))
        return GMR_NOREUSE;
    x = d->box.Left + msg->gpi_Mouse.X;
    y = d->box.Top + msg->gpi_Mouse.Y;
    if (d->vbar && InBox(&d->vbox, x, y))
        d->activechild = d->vscroll;
    else if (d->hbar && InBox(&d->hbox, x, y))
        d->activechild = d->hscroll;
    if (d->activechild != NULL)
    {
        r = ToChild(d, d->activechild, msg, GM_GOACTIVE);
        if (r != GMR_MEACTIVE)
            d->activechild = NULL;
        return r;
    }
    if (ie->ie_Class != IECLASS_RAWMOUSE || ie->ie_Code != SELECTDOWN)
        return GMR_NOREUSE;
    n = HitRow(d, x, y, &where);
    if (where != TREEHIT_NODE)
        return GMR_NOREUSE;
    mx = d->area.Left - d->left + n->tn_Depth * d->indent;
    if (HasMark(n) && x >= mx && x < mx + d->indent)
        return Report(cl, o, msg, Toggle(d, msg->gpi_GInfo, n), n);
    if (!d->multi)
        SelectOnly(d, msg->gpi_GInfo, n);
    else if ((ie->ie_Qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) && d->anchor != NULL)
        SelectRange(d, msg->gpi_GInfo, d->anchor, n, (ie->ie_Qualifier & IEQUALIFIER_CONTROL) != 0);
    else if (ie->ie_Qualifier & IEQUALIFIER_CONTROL)
        SelectOne(d, msg->gpi_GInfo, n, TREESEL_TOGGLE);
    else if (n->tn_Flags & TNF_SELECTED)
    {
        /* Kept for a drag of the selection; just n if released. */
        d->selected = d->anchor = n;
        d->pendingonly = TRUE;
    }
    else
        SelectOnly(d, msg->gpi_GInfo, n);
    if (n == d->lastclick && IIntuition->DoubleClick(d->lastsecs, d->lastmicros,
            ie->ie_TimeStamp.Seconds, ie->ie_TimeStamp.Microseconds))
    {
        d->lastclick = NULL;
        d->pendingonly = FALSE;
        return Report(cl, o, msg, TREEV_ACTIVATE, n);
    }
    d->lastclick = n;
    d->lastsecs = ie->ie_TimeStamp.Seconds;
    d->lastmicros = ie->ie_TimeStamp.Microseconds;
    d->state = STATE_PRESSED;
    d->press = n;
    d->pressx = x;
    d->pressy = y;
    d->dragging = FALSE;
    d->dropvalid = d->droproot = FALSE;
    d->drop = NULL;
    d->dragid = 0;
    d->candset = FALSE;
    d->ticks = 0;
    return GMR_MEACTIVE;
}

static uint32 HandleInput(Class *cl, Object *o, struct gpInput *msg)
{
    struct TreeData *d = (struct TreeData *)INST_DATA(cl, o);
    struct InputEvent *ie = msg->gpi_IEvent;
    struct TreeNode *n, *t;
    int32 x, y;
    BOOL dragged, root;

    if (d->activechild != NULL)
        return ToChild(d, d->activechild, msg, GM_HANDLEINPUT);
    if (d->state != STATE_PRESSED || d->press == NULL || ie == NULL)
    {
        EndDrag(d, msg->gpi_GInfo);
        return GMR_NOREUSE;
    }
    x = d->box.Left + msg->gpi_Mouse.X;
    y = d->box.Top + msg->gpi_Mouse.Y;
    switch (ie->ie_Class)
    {
    case IECLASS_RAWMOUSE:
        if (!d->dragging && (d->dragdrop || d->dragout) && ie->ie_Code != MENUDOWN &&
            (x - d->pressx > DRAG_START || d->pressx - x > DRAG_START ||
             y - d->pressy > DRAG_START || d->pressy - y > DRAG_START))
            StartDrag(d, msg->gpi_GInfo);
        /* Where the pointer is now, also on the release: a fast drag may
           bring no move event between it and the last one. */
        if (d->dragging && ie->ie_Code != MENUDOWN)
            UpdateDrop(o, d, msg->gpi_GInfo, x, y);
        if (ie->ie_Code == SELECTUP || ie->ie_Code == MENUDOWN)
        {
            n = d->press;
            t = d->drop;
            root = d->droproot;
            dragged = d->dragging;
            if (dragged && d->dropvalid && ie->ie_Code == SELECTUP)
            {
                d->droptarget = root ? NULL : t;
                d->dropdragid = d->dragid;
                EndDrag(d, msg->gpi_GInfo);
                return Report(cl, o, msg, TREEV_DROP, n);
            }
            if (dragged && d->dragout && ie->ie_Code == SELECTUP && !InBox(&d->box, x, y))
            {
                /* Outside the gadget: the application decides. */
                d->droptarget = NULL;
                d->dropdragid = d->dragid;
                d->dropx = x;
                d->dropy = y;
                EndDrag(d, msg->gpi_GInfo);
                return Report(cl, o, msg, TREEV_DROPOUT, n);
            }
            if (!dragged && d->pendingonly && ie->ie_Code == SELECTUP)
                SelectOnly(d, msg->gpi_GInfo, n);
            EndDrag(d, msg->gpi_GInfo);
            return Report(cl, o, msg, dragged ? TREEV_NONE : TREEV_SELECT, n);
        }
        break;
    case IECLASS_TIMER:
        /* Scrolls while the pointer is held above or below the list. */
        if (d->dragging && (++d->ticks & 1) == 0)
        {
            /* With TREEA_DragOut only near the gadget, so that a drag to
               somewhere else in the window does not scroll the list. */
            if (d->dragout && (x < d->box.Left || x >= d->box.Left + d->box.Width ||
                y < d->box.Top - d->rowh || y >= d->box.Top + d->box.Height + d->rowh))
                break;
            if (y < d->area.Top && d->top > 0)
                ScrollTo(d, msg->gpi_GInfo, d->top - 1, d->left);
            else if (y >= d->area.Top + d->area.Height && d->top + d->visrows < d->nrows)
                ScrollTo(d, msg->gpi_GInfo, d->top + 1, d->left);
            else
                break;
            d->drop = NULL;
            d->dropvalid = d->droproot = FALSE;
            d->candset = FALSE;
            UpdateDrop(o, d, msg->gpi_GInfo, x, y < d->area.Top ? d->area.Top : d->area.Top + d->area.Height - 1);
        }
        break;
    case IECLASS_RAWKEY:
        if (ie->ie_Code == RAW_ESC && d->dragging)
        {
            EndDrag(d, msg->gpi_GInfo);
            return Report(cl, o, msg, TREEV_NONE, NULL);
        }
        break;
    }
    return GMR_MEACTIVE;
}

static uint32 GoInactive(Class *cl, Object *o, struct gpGoInactive *msg)
{
    struct TreeData *d = (struct TreeData *)INST_DATA(cl, o);

    if (d->activechild != NULL)
    {
        IIntuition->IDoMethodA(d->activechild, (Msg)msg);
        d->activechild = NULL;
    }
    if (d->state != STATE_IDLE)
        EndDrag(d, msg->gpgi_GInfo);
    return 0;
}

/* The mouse wheel from window.class. */
static uint32 HandleScroll(Class *cl, Object *o, struct gpInput *msg)
{
    struct TreeData *d = (struct TreeData *)INST_DATA(cl, o);
    struct InputEvent *ie = msg->gpi_IEvent;
    int32 dy = 0, dx = 0, page;

    if (ie == NULL || !d->laidout)
        return GMR_REUSE;
    if (ie->ie_Class == IECLASS_MOUSEWHEEL)
    {
        dy = (int16)ie->ie_Y;
        dx = (int16)ie->ie_X;
    }
    else if (ie->ie_Class == IECLASS_RAWKEY)
    {
        switch (ie->ie_Code)
        {
        case NM_WHEEL_UP: dy = -1; break;
        case NM_WHEEL_DOWN: dy = 1; break;
        case NM_WHEEL_LEFT: dx = -1; break;
        case NM_WHEEL_RIGHT: dx = 1; break;
        }
    }
    if (dx == 0 && dy == 0)
        return GMR_REUSE;
    page = d->visrows > 1 ? d->visrows - 1 : 1;
    if (ie->ie_Qualifier & IEQUALIFIER_CONTROL)
        dy = dy < 0 ? -d->nrows : dy > 0 ? d->nrows : 0;
    else if (ie->ie_Qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT))
        dy *= page;
    ScrollTo(d, msg->gpi_GInfo, d->top + dy, d->left + dx * d->indent * 2);
    return GMR_NOREUSE;
}

/* ---- Application methods ---- */

static void ApplyTags(struct TreeData *d, struct TreeNode *n, struct TagItem *tags)
{
    struct TagItem *tag, *state = tags;
    STRPTR s;

    while ((tag = IUtility->NextTagItem(&state)) != NULL)
    {
        switch (tag->ti_Tag)
        {
        case TRNA_Label:
            if ((s = CopyString((CONST_STRPTR)tag->ti_Data)) != NULL)
            {
                IExec->FreeVec(n->tn_Label);
                n->tn_Label = s;
                n->tn_TextWidth = -1;
            }
            break;
        case TRNA_UserData:
            n->tn_UserData = (APTR)tag->ti_Data;
            break;
        case TRNA_Drawer:
            if (tag->ti_Data)
                n->tn_Flags |= TNF_DRAWER;
            else
                n->tn_Flags &= ~TNF_DRAWER;
            break;
        case TRNA_Selected:
            /* A node being inserted is not linked yet: Insert does it. */
            if (n->tn_Parent == NULL)
                d->insertsel = tag->ti_Data != 0;
            else
                SetSelectedFlag(d, n, tag->ti_Data != 0);
            break;
        case TRNA_Open:
            if (tag->ti_Data)
                n->tn_Flags |= TNF_OPEN;
            else
            {
                n->tn_Flags &= ~TNF_OPEN;
                SelectionOut(d, n);
            }
            break;
        case TRNA_Loaded:
            if (tag->ti_Data)
                n->tn_Flags |= TNF_LOADED;
            else
                n->tn_Flags &= ~TNF_LOADED;
            break;
        case TRNA_Style:
            n->tn_Style = tag->ti_Data & (FSF_BOLD | FSF_ITALIC | FSF_UNDERLINED);
            n->tn_TextWidth = -1;
            break;
        case TRNA_Pen:
            n->tn_Pen = (int16)(int32)tag->ti_Data;
            break;
        case TRNA_Color:
            if (tag->ti_Data == TNCOLOR_NONE)
                n->tn_Flags &= ~TNF_COLOR;
            else
            {
                n->tn_Flags |= TNF_COLOR;
                n->tn_Color = tag->ti_Data & 0xFFFFFF;
            }
            ObtainColor(d, n);
            break;
        case TRNA_Image:
            n->tn_Image = (Object *)tag->ti_Data;
            n->tn_ImageWidth = n->tn_ImageHeight = 0;
            if (n->tn_Image != NULL)
            {
                uint32 w = 0, h = 0;

                IIntuition->GetAttr(IA_Width, n->tn_Image, &w);
                IIntuition->GetAttr(IA_Height, n->tn_Image, &h);
                n->tn_ImageWidth = w;
                n->tn_ImageHeight = h;
            }
            break;
        }
    }
    if (n->tn_TextWidth < 0 && n->tn_Label != NULL)
        Measure(d, n);
}

static struct TreeNode *Insert(struct TreeData *d, struct tpInsert *msg)
{
    struct TreeNode *parent = msg->tpi_Parent != NULL ? msg->tpi_Parent : &d->root, *n, **rows, **old;
    int32 cap;

    if (d->count + 1 > d->rowcap)
    {
        cap = d->rowcap < 64 ? 64 : d->rowcap * 2;
        if ((rows = (struct TreeNode **)Alloc(cap * sizeof(*rows))) == NULL)
            return NULL;
        old = d->rows;
        if (old != NULL)
            IExec->CopyMem(old, rows, d->nrows * sizeof(*rows));
        d->rows = rows;
        BARRIER();
        d->rowcap = cap;
        IExec->FreeVec(old);
        RebuildRows(d);
    }
    if ((n = (struct TreeNode *)Alloc(sizeof(*n))) == NULL)
        return NULL;
    n->tn_TextWidth = -1;
    n->tn_Pen = -1;
    n->tn_ColorPen = -1;
    d->insertsel = FALSE;
    ApplyTags(d, n, msg->tpi_Tags);
    if (n->tn_Label == NULL && (n->tn_Label = CopyString("")) == NULL)
    {
        ReleaseColor(d, n);
        IExec->FreeVec(n);
        return NULL;
    }
    if (n->tn_TextWidth < 0)
        Measure(d, n);
    Link(n, parent, msg->tpi_After);
    n->tn_Depth = parent->tn_Depth + 1;
    if (d->insertsel)
        SetSelectedFlag(d, n, TRUE);
    if (parent != &d->root)
        parent->tn_Flags |= TNF_DRAWER;
    d->count++;
    if (EntryWidth(d, n) > d->allw)
        d->allw = EntryWidth(d, n);
    if (d->laidout)
        EnsureBuffer(d);
    if (Shown(d, n))
        Changed(d, msg->tpi_GInfo);
    else
    {
        RebuildRows(d);
        if (d->laidout && parent != &d->root && Shown(d, parent))
        {
            /* The parent's mark may have just appeared. */
            struct RastPort *rp;

            if (msg->tpi_GInfo != NULL && !d->quiet && (rp = IIntuition->ObtainGIRPort(msg->tpi_GInfo)) != NULL)
            {
                DrawRow(d, rp, RowOf(d, parent));
                IIntuition->ReleaseGIRPort(rp);
            }
        }
    }
    return n;
}

static void StopDrag(struct TreeData *d)
{
    d->state = STATE_IDLE;
    d->dragging = d->dropvalid = d->droproot = FALSE;
    d->press = d->drop = NULL;
    d->dragid = 0;
    d->candset = FALSE;
    d->pendingonly = FALSE;
}

/* Forgets what points into the nodes about to be freed. */
static void Forget(struct TreeData *d, struct TreeNode *sub)
{
#define GONE(p) ((p) != NULL && Inside((p), sub))
    if (GONE(d->selected))
        d->selected = NULL;
    if (GONE(d->anchor))
        d->anchor = NULL;
    d->candset = FALSE;
    if (GONE(d->press) || GONE(d->drop))
        StopDrag(d);
    if (GONE(d->lastclick))
        d->lastclick = NULL;
    if (GONE(d->eventnode))
        d->eventnode = NULL;
    if (GONE(d->droptarget))
        d->droptarget = NULL;
    for (int i = 0; i < d->qcount; i++)
    {
        struct TreeEvent *e = &d->queue[(d->qhead + i) % EVENTS];

        if (GONE(e->te_Node))
            e->te_Node = NULL, e->te_Event = TREEV_NONE;
        if (GONE(e->te_Target))
            e->te_Node = NULL, e->te_Event = TREEV_NONE;
    }
#undef GONE
}

static void Remove(struct TreeData *d, struct tpNode *msg)
{
    struct TreeNode *n = msg->tpn_Node, *parent;
    struct RastPort *rp;
    BOOL shown;

    if (n == NULL || n == &d->root || n->tn_Parent == NULL)
        return;
    shown = Shown(d, n);
    parent = n->tn_Parent;
    Forget(d, n);
    Unlink(n);
    /* The rows must not hold it before it is freed. */
    RebuildRows(d);
    FreeChildren(d, n);
    ReleaseColor(d, n);
    IExec->FreeVec(n->tn_Label);
    IExec->FreeVec(n);
    d->count--;
    if (shown)
        Changed(d, msg->tpn_GInfo);
    else if (d->laidout && !d->quiet && parent != &d->root && Shown(d, parent) &&
        msg->tpn_GInfo != NULL && (rp = IIntuition->ObtainGIRPort(msg->tpn_GInfo)) != NULL)
    {
        /* The parent's mark may have gone. */
        DrawRow(d, rp, RowOf(d, parent));
        IIntuition->ReleaseGIRPort(rp);
    }
}

static void Clear(struct TreeData *d, struct tpNode *msg)
{
    struct TreeNode *n = msg->tpn_Node != NULL ? msg->tpn_Node : &d->root;
    struct TreeNode *c;

    for (c = n->tn_First; c != NULL; c = c->tn_Next)
        Forget(d, c);
    /* Unhook the children first so that the rows never hold freed nodes. */
    c = n->tn_First;
    n->tn_First = n->tn_Last = NULL;
    RebuildRows(d);
    n->tn_First = c;
    FreeChildren(d, n);
    if (n == &d->root)
        d->top = d->left = 0;
    Grown(d, msg->tpn_GInfo);
}

static BOOL Move(struct TreeData *d, struct tpMove *msg)
{
    struct TreeNode *n = msg->tpm_Node, *parent = msg->tpm_Parent != NULL ? msg->tpm_Parent : &d->root;

    if (n == NULL || n == &d->root || Inside(parent, n))
        return FALSE;
    if (msg->tpm_After != TREE_FIRST && msg->tpm_After != TREE_LAST && msg->tpm_After != TREE_SORTED &&
        msg->tpm_After == n)
        return FALSE;
    if (Inside(d->press, n) || Inside(d->drop, n))
        StopDrag(d);
    Unlink(n);
    Link(n, parent, msg->tpm_After);
    SetDepths(n, parent->tn_Depth + 1);
    if (parent != &d->root)
        parent->tn_Flags |= TNF_DRAWER;
    HiddenOut(d, n);
    Grown(d, msg->tpm_GInfo);
    return TRUE;
}

static BOOL MakeVisible(struct TreeData *d, struct tpNode *msg)
{
    struct TreeNode *p;

    if (msg->tpn_Node == NULL)
        return FALSE;
    for (p = msg->tpn_Node->tn_Parent; p != NULL && p != &d->root; p = p->tn_Parent)
        if (!(p->tn_Flags & TNF_LOADED))
            return FALSE;
    for (p = msg->tpn_Node->tn_Parent; p != NULL && p != &d->root; p = p->tn_Parent)
        p->tn_Flags |= TNF_OPEN;
    Changed(d, msg->tpn_GInfo);
    if (d->laidout)
        ShowRow(d, msg->tpn_GInfo, RowOf(d, msg->tpn_Node));
    return TRUE;
}

static uint32 Key(struct TreeData *d, struct tpKey *msg)
{
    struct GadgetInfo *gi = msg->tpk_GInfo;
    struct TreeNode *n = d->selected;
    int32 r = n != NULL ? RowOf(d, n) : -1, page = d->visrows > 1 ? d->visrows - 1 : 1;
    uint32 ev = TREEV_NONE;
    BOOL shift = (msg->tpk_Qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
    BOOL alt = (msg->tpk_Qualifier & (IEQUALIFIER_LALT | IEQUALIFIER_RALT)) != 0;

    if (msg->tpk_Code & IECODE_UP_PREFIX)
        return TREEV_NONE;

    /* Pages: Alt, or Shift without multi-select (there it extends). */
    if (!alt && !(shift && !d->multi))
        page = 1;
    switch (msg->tpk_Code)
    {
    case RAW_SPACE:
        if (d->multi && n != NULL)
        {
            SelectOne(d, gi, n, TREESEL_TOGGLE);
            ev = TREEV_SELECT;
        }
        break;
    case RAW_UP:
    case RAW_DOWN:
    case RAW_PGUP:
    case RAW_PGDN:
    case RAW_HOME:
    case RAW_END:
        if (d->nrows == 0)
            break;
        if (msg->tpk_Code == RAW_PGUP || msg->tpk_Code == RAW_PGDN)
            page = d->visrows > 1 ? d->visrows - 1 : 1;
        if (msg->tpk_Code == RAW_HOME)
            r = 0;
        else if (msg->tpk_Code == RAW_END)
            r = d->nrows - 1;
        else if (r < 0)
            r = (msg->tpk_Code == RAW_UP || msg->tpk_Code == RAW_PGUP) ? d->nrows - 1 : 0;
        else
            r += (msg->tpk_Code == RAW_UP || msg->tpk_Code == RAW_PGUP) ? -page : page;
        if (r < 0)
            r = 0;
        if (r >= d->nrows)
            r = d->nrows - 1;
        if (d->multi && shift)
        {
            SelectRange(d, gi, d->anchor != NULL ? d->anchor : d->rows[r], d->rows[r], FALSE);
            if (d->anchor == NULL)
                d->anchor = d->rows[r];
            ev = TREEV_SELECT;
        }
        else if (d->rows[r] != d->selected || !(d->rows[r]->tn_Flags & TNF_SELECTED) ||
            (d->multi && CountSelected(d) > 1))
        {
            SelectOnly(d, gi, d->rows[r]);
            ev = TREEV_SELECT;
        }
        ShowRow(d, gi, r);
        break;
    case RAW_LEFT:
        if (n == NULL)
            break;
        if ((n->tn_Flags & TNF_OPEN) && HasMark(n))
            ev = Toggle(d, gi, n);
        else if (n->tn_Parent != &d->root)
        {
            SelectOnly(d, gi, n->tn_Parent);
            ev = TREEV_SELECT;
        }
        if (d->selected != NULL)
            ShowRow(d, gi, RowOf(d, d->selected));
        break;
    case RAW_RIGHT:
        if (n == NULL)
            break;
        if (HasMark(n) && !(n->tn_Flags & TNF_OPEN))
            ev = Toggle(d, gi, n);
        else if ((n->tn_Flags & TNF_OPEN) && n->tn_First != NULL)
        {
            SelectOnly(d, gi, n->tn_First);
            ev = TREEV_SELECT;
        }
        if (d->selected != NULL)
            ShowRow(d, gi, RowOf(d, d->selected));
        break;
    case RAW_RETURN:
    case RAW_ENTER:
        if (n != NULL)
            ev = TREEV_ACTIVATE;
        break;
    }
    if (ev != TREEV_NONE)
    {
        d->event = ev;
        d->eventnode = ev == TREEV_SELECT ? d->selected : n;
    }
    return ev;
}

static BOOL GetEvent(struct TreeData *d, struct tpGetEvent *msg)
{
    while (d->qcount > 0)
    {
        *msg->tpg_Event = d->queue[d->qhead];
        d->qhead = (d->qhead + 1) % EVENTS;
        d->qcount--;
        if (msg->tpg_Event->te_Event != TREEV_NONE)
            return TRUE;
    }
    return FALSE;
}

/* Safe on the input task: reads only, and not while the application
   is changing things. */
static struct TreeNode *NodeAt(struct TreeData *d, struct tpNodeAt *msg)
{
    struct TreeNode *n = NULL;
    uint32 where = TREEHIT_BUSY;

    if (d->changing == 0)
    {
        n = HitRow(d, msg->tpa_X, msg->tpa_Y, &where);
        if (d->changing != 0)
        {
            n = NULL;
            where = TREEHIT_BUSY;
        }
    }
    if (msg->tpa_Where != NULL)
        *msg->tpa_Where = where;
    return n;
}

/* ---- Attributes ---- */

static uint32 SetAttrs(Class *cl, Object *o, struct opSet *msg)
{
    struct TreeData *d = (struct TreeData *)INST_DATA(cl, o);
    struct TagItem *tag, *state = msg->ops_AttrList;
    struct GadgetInfo *gi = msg->ops_GInfo;
    BOOL redraw = FALSE, wasquiet = d->quiet;

    while ((tag = IUtility->NextTagItem(&state)) != NULL)
    {
        switch (tag->ti_Tag)
        {
        case TREEA_Selected:
            SelectOnly(d, msg->MethodID == OM_NEW ? NULL : gi, (struct TreeNode *)tag->ti_Data);
            break;
        case TREEA_MultiSelect:
            if ((tag->ti_Data != 0) != d->multi)
            {
                d->multi = tag->ti_Data != 0;
                if (!d->multi)
                {
                    /* Back to one: the current node, if selected. */
                    struct TreeNode *cur = d->selected;
                    BOOL was = cur != NULL && (cur->tn_Flags & TNF_SELECTED);

                    ClearInside(&d->root);
                    d->selected = NULL;
                    SelectOnly(d, NULL, was ? cur : NULL);
                    redraw = TRUE;
                }
            }
            break;
        case TREEA_Top:
            if (d->laidout)
                ScrollTo(d, gi, (int32)tag->ti_Data, d->left);
            else
                d->top = (int32)tag->ti_Data;
            break;
        case TREEA_DropHook:
            d->drophook = (struct Hook *)tag->ti_Data;
            break;
        case TREEA_DragDrop:
            d->dragdrop = tag->ti_Data != 0;
            break;
        case TREEA_DragOut:
            d->dragout = tag->ti_Data != 0;
            break;
        case TREEA_DragPointer:
            d->dragpointer = tag->ti_Data != 0;
            break;
        case TREEA_Quiet:
            d->quiet = tag->ti_Data != 0;
            break;
        case TREEA_MinRows:
            d->minrows = tag->ti_Data;
            break;
        case TREEA_MinChars:
            d->minchars = tag->ti_Data;
            break;
        case GA_Disabled:
            redraw = TRUE;
            break;
        }
    }
    if (wasquiet && !d->quiet)
        redraw = TRUE;
    if (redraw && msg->MethodID != OM_NEW)
        Redraw(d, gi, DRAW_ALL);
    return 0;
}

static uint32 GetAttr(Class *cl, Object *o, struct opGet *msg)
{
    struct TreeData *d = (struct TreeData *)INST_DATA(cl, o);
    uint32 *store = msg->opg_Storage;

    switch (msg->opg_AttrID)
    {
    case TREEA_Selected: *store = (uint32)d->selected; return 1;
    case TREEA_Top: *store = d->top; return 1;
    case TREEA_Event: *store = d->event; return 1;
    case TREEA_EventNode: *store = (uint32)d->eventnode; return 1;
    case TREEA_DropTarget: *store = (uint32)d->droptarget; return 1;
    case TREEA_DropHook: *store = (uint32)d->drophook; return 1;
    case TREEA_DragDrop: *store = d->dragdrop; return 1;
    case TREEA_DragOut: *store = d->dragout; return 1;
    case TREEA_DragPointer: *store = d->dragpointer; return 1;
    case TREEA_DropX: *store = (uint32)d->dropx; return 1;
    case TREEA_DropY: *store = (uint32)d->dropy; return 1;
    case TREEA_Root: *store = (uint32)&d->root; return 1;
    case TREEA_Quiet: *store = d->quiet; return 1;
    case TREEA_NumSelected: *store = CountSelected(d); return 1;
    }
    return IIntuition->IDoSuperMethodA(cl, o, (Msg)msg);
}

/* ---- Object ---- */

static void Dispose(Class *cl, Object *o)
{
    struct TreeData *d = (struct TreeData *)INST_DATA(cl, o);

    FreeChildren(d, &d->root);
    IExec->FreeVec(d->rows);
    d->rows = NULL;
    if (d->buf != NULL)
    {
        IGraphics->WaitBlit();
        IGraphics->FreeBitMap(d->buf);
    }
    if (d->ownfont && d->font != NULL)
        IGraphics->CloseFont(d->font);
    if (d->frame != NULL)
        IIntuition->DisposeObject(d->frame);
    if (d->vscroll != NULL)
        IIntuition->DisposeObject(d->vscroll);
    if (d->hscroll != NULL)
        IIntuition->DisposeObject(d->hscroll);
}

static Object *New(Class *cl, Object *o, struct opSet *msg)
{
    struct TreeData *d;
    struct TextAttr *ta;
    struct TextFont *font;
    Class *sc = IScroller->SCROLLER_GetClass();

    if ((o = (Object *)IIntuition->IDoSuperMethodA(cl, o, (Msg)msg)) == NULL)
        return NULL;
    d = (struct TreeData *)INST_DATA(cl, o);
    ZeroMem(d, sizeof(*d));
    d->root.tn_Depth = -1;
    d->root.tn_Flags = TNF_DRAWER | TNF_OPEN | TNF_LOADED;
    d->dragdrop = TRUE;
    d->dragpointer = TRUE;
    d->minrows = 3;
    d->minchars = 10;
    d->rowh = 10;
    d->indent = 10;
    IGraphics->InitRastPort(&d->measure);
    ((struct Gadget *)o)->Activation |= GACT_RELVERIFY;
    d->frame = (Object *)IIntuition->NewObject(NULL, "frameiclass", IA_FrameType, FRAME_BUTTON,
        IA_Recessed, TRUE, IA_EdgesOnly, TRUE, TAG_DONE);
    d->vscroll = (Object *)IIntuition->NewObject(sc, NULL, SCROLLER_Orientation, SORIENT_VERT,
        SCROLLER_Arrows, TRUE, TAG_DONE);
    d->hscroll = (Object *)IIntuition->NewObject(sc, NULL, SCROLLER_Orientation, SORIENT_HORIZ,
        SCROLLER_Arrows, TRUE, SCROLLER_ArrowDelta, 16, TAG_DONE);
    if (d->frame == NULL || d->vscroll == NULL || d->hscroll == NULL)
    {
        IIntuition->ICoerceMethod(cl, o, OM_DISPOSE);
        return NULL;
    }
    if ((ta = (struct TextAttr *)IUtility->GetTagData(GA_TextAttr, 0, msg->ops_AttrList)) != NULL &&
        (font = IDiskfont->OpenDiskFont(ta)) != NULL)
    {
        d->ownfont = TRUE;
        UseFont(d, font);
    }
    SetAttrs(cl, o, msg);
    return o;
}

static uint32 Domain(Class *cl, Object *o, struct gpDomain *msg)
{
    struct TreeData *d = o != NULL ? (struct TreeData *)INST_DATA(cl, o) : NULL;
    struct TextFont *f = d != NULL && d->ownfont ? d->font : NULL;
    int32 rowh, cw, w, h, rows = d != NULL ? d->minrows : 3, chars = d != NULL ? d->minchars : 10;

    if (f == NULL && msg->gpd_RPort != NULL)
        f = msg->gpd_RPort->Font;
    rowh = f != NULL ? f->tf_YSize + 2 : 10;
    cw = f != NULL ? f->tf_XSize : 8;
    w = chars * cw + rowh + 4 + 16 + 8;
    h = rows * rowh + 4 + 16;
    switch (msg->gpd_Which)
    {
    case GDOMAIN_NOMINAL:
        w *= 2;
        h *= 2;
        break;
    case GDOMAIN_MAXIMUM:
        w = h = 16384;
        break;
    }
    msg->gpd_Domain.Left = msg->gpd_Domain.Top = 0;
    msg->gpd_Domain.Width = w;
    msg->gpd_Domain.Height = h;
    return 1;
}

static uint32 Render(Class *cl, Object *o, struct gpRender *msg)
{
    struct TreeData *d = (struct TreeData *)INST_DATA(cl, o);
    struct IBox b;

    if (msg->gpr_GInfo == NULL || msg->gpr_RPort == NULL)
        return 0;
    GadgetBox((struct Gadget *)o, msg->gpr_GInfo, &b);
    if (!d->laidout || b.Left != d->box.Left || b.Top != d->box.Top ||
        b.Width != d->box.Width || b.Height != d->box.Height || msg->gpr_GInfo->gi_DrInfo != d->dri)
        Layout(d, (struct Gadget *)o, msg->gpr_GInfo, FALSE);
    if (!d->laidout || d->quiet)
        return 0;
    DrawAll(d, msg->gpr_GInfo, msg->gpr_RPort);
    return 1;
}

static uint32 Dispatch(Class *cl, Object *o, Msg msg)
{
    struct TreeData *d;
    uint32 r;

    switch (msg->MethodID)
    {
    case OM_NEW:
        return (uint32)New(cl, o, (struct opSet *)msg);
    case OM_DISPOSE:
        d = (struct TreeData *)INST_DATA(cl, o);
        d->changing++;
        BARRIER();
        Dispose(cl, o);
        return IIntuition->IDoSuperMethodA(cl, o, msg);
    case OM_GET:
        return GetAttr(cl, o, (struct opGet *)msg);
    case GM_DOMAIN:
        return Domain(cl, o, (struct gpDomain *)msg);
    case GM_HITTEST:
        return GMR_GADGETHIT;
    case GM_RENDER:
        d = (struct TreeData *)INST_DATA(cl, o);
        d->changing++;
        BARRIER();
        r = Render(cl, o, (struct gpRender *)msg);
        BARRIER();
        d->changing--;
        return r;
    case GM_GOACTIVE:
        return GoActive(cl, o, (struct gpInput *)msg);
    case GM_HANDLEINPUT:
        return HandleInput(cl, o, (struct gpInput *)msg);
    case GM_GOINACTIVE:
        return GoInactive(cl, o, (struct gpGoInactive *)msg);
    case GM_HANDLESCROLL:
        d = (struct TreeData *)INST_DATA(cl, o);
        d->changing++;
        BARRIER();
        r = HandleScroll(cl, o, (struct gpInput *)msg);
        BARRIER();
        d->changing--;
        return r;
    case TREEM_NODEAT:
        return (uint32)NodeAt((struct TreeData *)INST_DATA(cl, o), (struct tpNodeAt *)msg);
    }

    /* The rest may change what TREEM_NODEAT reads. */
    d = (struct TreeData *)INST_DATA(cl, o);
    switch (msg->MethodID)
    {
    case OM_SET:
    case OM_UPDATE:
        d->changing++;
        BARRIER();
        r = IIntuition->IDoSuperMethodA(cl, o, msg);
        r |= SetAttrs(cl, o, (struct opSet *)msg);
        break;
    case GM_LAYOUT:
        d->changing++;
        BARRIER();
        IIntuition->IDoSuperMethodA(cl, o, msg);
        /* GM_LAYOUT runs on input.device without LAYOUT_DeferLayout:
           allocate only on another task. */
        Layout(d, (struct Gadget *)o, ((struct gpLayout *)msg)->gpl_GInfo, !OnInputTask());
        r = 0;
        break;
    case TREEM_INSERT:
        d->changing++;
        BARRIER();
        r = (uint32)Insert(d, (struct tpInsert *)msg);
        break;
    case TREEM_REMOVE:
        d->changing++;
        BARRIER();
        Remove(d, (struct tpNode *)msg);
        r = 0;
        break;
    case TREEM_CLEAR:
        d->changing++;
        BARRIER();
        Clear(d, (struct tpNode *)msg);
        r = 0;
        break;
    case TREEM_SETNODE:
        d->changing++;
        BARRIER();
        if (((struct tpSetNode *)msg)->tps_Node != NULL && ((struct tpSetNode *)msg)->tps_Node != &d->root)
        {
            ApplyTags(d, ((struct tpSetNode *)msg)->tps_Node, ((struct tpSetNode *)msg)->tps_Tags);
            Grown(d, ((struct tpSetNode *)msg)->tps_GInfo);
        }
        r = 0;
        break;
    case TREEM_MOVE:
        d->changing++;
        BARRIER();
        r = Move(d, (struct tpMove *)msg);
        break;
    case TREEM_MAKEVISIBLE:
        d->changing++;
        BARRIER();
        r = MakeVisible(d, (struct tpNode *)msg);
        break;
    case TREEM_KEY:
        d->changing++;
        BARRIER();
        r = Key(d, (struct tpKey *)msg);
        break;
    case TREEM_SELECT:
        d->changing++;
        BARRIER();
        {
            struct tpSelect *m = (struct tpSelect *)msg;

            if (m->tpse_Mode == TREESEL_CLEAR || (m->tpse_Mode == TREESEL_ONLY && m->tpse_Node == NULL))
            {
                if (d->multi)
                {
                    ClearInside(&d->root);
                    d->selected = d->anchor = NULL;
                    d->pendingonly = FALSE;
                    Redraw(d, m->tpse_GInfo, DRAW_LIST);
                }
                else
                    SelectOnly(d, m->tpse_GInfo, NULL);
            }
            else if (m->tpse_Node != NULL && m->tpse_Node != &d->root)
            {
                if (m->tpse_Mode == TREESEL_ONLY)
                    SelectOnly(d, m->tpse_GInfo, m->tpse_Node);
                else
                    SelectOne(d, m->tpse_GInfo, m->tpse_Node, m->tpse_Mode);
            }
        }
        r = 0;
        break;
    case TREEM_FREEPENS:
        d->changing++;
        BARRIER();
        ColorsFor(d, &d->root, FALSE);
        d->penscr = NULL;
        Redraw(d, ((struct tpNode *)msg)->tpn_GInfo, DRAW_LIST);
        r = 0;
        break;
    case TREEM_GETEVENT:
        d->changing++;
        BARRIER();
        r = GetEvent(d, (struct tpGetEvent *)msg);
        break;
    case TREEM_SCROLL:
        d->changing++;
        BARRIER();
        if (d->laidout)
            ScrollTo(d, ((struct tpScroll *)msg)->tpsc_GInfo,
                d->top + ((struct tpScroll *)msg)->tpsc_Rows, d->left + ((struct tpScroll *)msg)->tpsc_Pixels);
        r = 0;
        break;
    default:
        return IIntuition->IDoSuperMethodA(cl, o, msg);
    }
    BARRIER();
    d->changing--;
    return r;
}

Class *InitProjectExplorerClass(void)
{
    if (treeclass == NULL &&
        (treeclass = IIntuition->MakeClass(NULL, "gadgetclass", NULL, sizeof(struct TreeData), 0)) != NULL)
        treeclass->cl_Dispatcher.h_Entry = (HOOKFUNC)Dispatch;
    return treeclass;
}

void FreeProjectExplorerClass(void)
{
    if (treeclass != NULL && IIntuition->FreeClass(treeclass))
        treeclass = NULL;
}
