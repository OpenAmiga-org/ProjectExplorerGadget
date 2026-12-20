/*
** File:        projectexplorerdemo.c
** Description: The ProjectExplorer gadget class in a ReAction window.
**
** OpenAmiga.org
** This file is part of the OpenAmiga "ProjectExplorerGadget" project.
**
** For more information look at:
** http://openamiga.org/?function=gitproject&name=ProjectExplorerGadget
**
** Public domain: see LICENSE in the release archive.
*/

/* The gadget in a ReAction window as the project tree of a software IDE:
   a made-up C project whose folders fill in when first opened (as if
   read from disk), with version-control states shown as label colours.
   Multiple selection (SINGLE for one); drag entries onto folders (or below
   the last entry; the read-only SDK folder refuses them); the context
   menu works on the entry under the pointer; cursor keys and Return work
   in the window. Nothing on disk is touched. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <exec/types.h>
#include <dos/dos.h>
#include <graphics/modeid.h>
#include <graphics/displayinfo.h>
#include <intuition/intuition.h>
#include <intuition/menuclass.h>
#include <intuition/imageclass.h>
#include <graphics/rpattr.h>
#include <classes/window.h>
#include <gadgets/layout.h>
#include <gadgets/button.h>
#include <reaction/reaction.h>
#include <reaction/reaction_macros.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/utility.h>
#include <proto/window.h>
#include <proto/layout.h>
#include <proto/button.h>

#include "projectexplorer.h"

enum {GID_TREE = 1, GID_NEWDRAWER, GID_NEWITEM, GID_RENAME, GID_REMOVE, GID_FILL, GID_CLEAR, GID_STATUS};
enum {CTX_NEWDRAWER = 1, CTX_RENAME, CTX_DELETE, CTX_NONE};

static Object *tree, *status;
static struct Window *win;
static Object *ctxmenu;
static int serial = 0;

/* ---- File icons (TRNA_Image): a small image class of the demo's own ----

   Any imageclass object will do; this one draws a folder or a page with a
   coloured band for the file type, in RGB on 16- to 32-bit screens and
   with the screen's DrawInfo pens on palette screens. One object per kind
   is shared by all nodes (the tree does not dispose of images). */
enum {K_FOLDER, K_C, K_H, K_DOC, K_MAKE, K_LOG, K_OTHER, K_COUNT};
#define FIA_Kind (TAG_USER + 0x50450001)

/* The read-only SDK folder: nothing goes into it or out of it. Read by
   the drop hook on the input task (pointer compares only). */
static struct TreeNode *volatile sdk;

static BOOL InSdk(struct TreeNode *n)
{
    for (; n != NULL; n = n->tn_Parent)
        if (n == sdk)
            return TRUE;
    return FALSE;
}

static Class *iconclass;
static Object *icons[K_COUNT];

static void IconPen(struct RastPort *rp, BOOL rgb, uint32 color, uint16 pen)
{
    if (rgb)
        IGraphics->SetRPAttrs(rp, RPTAG_APenColor, 0xFF000000 | color, TAG_DONE);
    else
        IGraphics->SetAPen(rp, pen);
}

static void IconBox(struct RastPort *rp, int32 x0, int32 y0, int32 x1, int32 y1)
{
    if (x1 >= x0 && y1 >= y0)
        IGraphics->RectFill(rp, x0, y0, x1, y1);
}

static void DrawIcon(struct Image *im, uint32 kind, struct impDraw *msg, int32 w, int32 h)
{
    static const uint32 bands[K_COUNT] = {0, 0x3060C0, 0x8040A0, 0x40A040, 0xD08020, 0x909090, 0};
    struct RastPort *rp = msg->imp_RPort;
    uint16 *pens = msg->imp_DrInfo != NULL ? msg->imp_DrInfo->dri_Pens : NULL;
    int32 x0 = im->LeftEdge + msg->imp_Offset.X, y0 = im->TopEdge + msg->imp_Offset.Y;
    int32 x1 = x0 + w - 1, y1 = y0 + h - 1, fold = w / 3;
    BOOL rgb = IGraphics->GetBitMapAttr(rp->BitMap, BMA_DEPTH) > 8;
    /* Pens without a DrawInfo: 1 dark, 2 light (the Workbench order). On
       a selected row of a palette screen the fill pen is the background. */
    uint16 dark = pens != NULL ? pens[SHADOWPEN] : 1, light = pens != NULL ? pens[SHINEPEN] : 2;
    uint16 fill = pens == NULL ? 2 : msg->imp_State == IDS_SELECTED ? pens[SHINEPEN] : pens[FILLPEN];
    uint16 band = pens == NULL ? 1 : msg->imp_State == IDS_SELECTED ? pens[TEXTPEN] : pens[FILLPEN];
    uint8 apen = (uint8)IGraphics->GetAPen(rp);
    BOOL fgcolor = (rp->Flags & RPF_USE_FGCOLOR) != 0;
    uint32 fgrgb = 0;

    if (fgcolor)
        IGraphics->GetRPAttrs(rp, RPTAG_APenColor, &fgrgb, TAG_DONE);

    if (kind == K_FOLDER)
    {
        int32 top = y0 + h / 4;

        IconPen(rp, rgb, 0x8A6418, dark);                             /* outline */
        IconBox(rp, x0, y0 + 1, x0 + w / 2, top);                     /* tab */
        IconBox(rp, x0, top, x1, y1 - 1);
        IconPen(rp, rgb, 0xF0C050, fill);                             /* body */
        IconBox(rp, x0 + 1, y0 + 2, x0 + w / 2 - 1, top);
        IconBox(rp, x0 + 1, top + 1, x1 - 1, y1 - 2);
    }
    else
    {
        x0++, x1--;
        IconPen(rp, rgb, 0x606060, dark);                             /* outline */
        IconBox(rp, x0, y0, x1 - fold, y1);
        IconBox(rp, x0, y0 + fold, x1, y1);
        IconPen(rp, rgb, 0xFFFFFF, light);                            /* page */
        IconBox(rp, x0 + 1, y0 + 1, x1 - fold - 1, y1 - 1);
        IconBox(rp, x0 + 1, y0 + fold + 1, x1 - 1, y1 - 1);
        IconPen(rp, rgb, 0xB0B0B0, dark);                             /* the fold */
        IconBox(rp, x1 - fold, y0 + 1, x1 - fold, y0 + fold);
        IconBox(rp, x1 - fold, y0 + fold, x1 - 1, y0 + fold);
        if (bands[kind] != 0)
        {
            IconPen(rp, rgb, bands[kind], band);                      /* file type */
            IconBox(rp, x0 + 2, y1 - h / 3, x1 - 2, y1 - 2);
        }
    }
    /* Leave the RastPort as it was: the tree draws the label next. */
    IGraphics->SetAPen(rp, apen);
    rp->Flags &= ~RPF_USE_FGCOLOR;
    if (fgcolor)
        IGraphics->SetRPAttrs(rp, RPTAG_APenColor, fgrgb, TAG_DONE);
}

static uint32 IconDispatch(Class *cl, Object *o, Msg msg)
{
    uint32 *kind;

    switch (msg->MethodID)
    {
    case OM_NEW:
        if ((o = (Object *)IIntuition->IDoSuperMethodA(cl, o, msg)) != NULL)
        {
            kind = (uint32 *)INST_DATA(cl, o);
            *kind = IUtility->GetTagData(FIA_Kind, K_OTHER, ((struct opSet *)msg)->ops_AttrList);
        }
        return (uint32)o;
    case IM_DRAW:
        DrawIcon((struct Image *)o, *(uint32 *)INST_DATA(cl, o), (struct impDraw *)msg,
            ((struct Image *)o)->Width, ((struct Image *)o)->Height);
        return 0;
    case IM_DRAWFRAME:
        DrawIcon((struct Image *)o, *(uint32 *)INST_DATA(cl, o), (struct impDraw *)msg,
            ((struct impDraw *)msg)->imp_Dimensions.Width, ((struct impDraw *)msg)->imp_Dimensions.Height);
        return 0;
    }
    return IIntuition->IDoSuperMethodA(cl, o, msg);
}

/* The icons, as high as the tree's font: its rows are that plus 2 (an
   image higher than a row is not drawn). */
static void MakeIcons(uint16 size)
{
    int k;

    if ((iconclass = IIntuition->MakeClass(NULL, "imageclass", NULL, sizeof(uint32), 0)) == NULL)
        return;
    iconclass->cl_Dispatcher.h_Entry = (HOOKFUNC)IconDispatch;
    for (k = 0; k < K_COUNT; k++)
        icons[k] = (Object *)IIntuition->NewObject(iconclass, NULL, IA_Width, size, IA_Height, size,
            FIA_Kind, k, TAG_DONE);
}

static void FreeIcons(void)
{
    int k;

    for (k = 0; k < K_COUNT; k++)
        if (icons[k] != NULL)
            IIntuition->DisposeObject(icons[k]);
    if (iconclass != NULL)
        IIntuition->FreeClass(iconclass);
}

static Object *IconFor(const char *name, BOOL folder)
{
    size_t len = strlen(name);

    if (folder)
        return icons[K_FOLDER];
    if (len > 2 && strcmp(name + len - 2, ".c") == 0)
        return icons[K_C];
    if (len > 2 && strcmp(name + len - 2, ".h") == 0)
        return icons[K_H];
    if ((len > 3 && strcmp(name + len - 3, ".md") == 0) || strcmp(name, "README") == 0)
        return icons[K_DOC];
    if (strcmp(name, "makefile") == 0)
        return icons[K_MAKE];
    if (len > 4 && strcmp(name + len - 4, ".log") == 0)
        return icons[K_LOG];
    return icons[K_OTHER];
}
static uint32 lastcode = 0;
static uint32 shownhookcalls = 0;  /* WMHI_GADGETUP's code, shown in the status */

/* Set by the context menu hook (input task): no DOS, no allocation. */
static volatile uint32 hookcalls, hookwhere;
static struct TreeNode *volatile hooknode;

static const char *EventName(uint32 ev)
{
    static const char *names[] = {"none", "select", "activate", "expand", "open", "close", "drop", "drop out"};

    return ev < sizeof(names) / sizeof(names[0]) ? names[ev] : "?";
}

static void Status(const char *fmt, const char *a, const char *b)
{
    static char text[200];

    snprintf(text, sizeof(text), fmt, a, b);
    IIntuition->SetGadgetAttrs((struct Gadget *)status, win, NULL, GA_Text, text, TAG_DONE);
}

static const char *NodeName(struct TreeNode *n)
{
    return n != NULL ? (const char *)n->tn_Label : "(root)";
}

/* The selected nodes, or those a drop moves, collected before any is
   changed; without those inside another (they go with it). */
static struct TreeNode **Collect(const struct TreeEvent *drop, uint32 *count)
{
    struct TreeNode **list, *n, *p;
    uint32 max = 0, i = 0;

    if (drop != NULL)
        for (n = TreeNextDropped(tree, drop, NULL); n != NULL; n = TreeNextDropped(tree, drop, n))
            max++;
    else
        IIntuition->GetAttr(TREEA_NumSelected, tree, &max);
    if ((list = (struct TreeNode **)malloc((max + 1) * sizeof(*list))) == NULL)
        return NULL;
    for (n = drop != NULL ? TreeNextDropped(tree, drop, NULL) : TreeNextSelected(tree, NULL);
         n != NULL && i <= max;
         n = drop != NULL ? TreeNextDropped(tree, drop, n) : TreeNextSelected(tree, n))
    {
        for (p = n->tn_Parent; p != NULL && !(drop == NULL && (p->tn_Flags & TNF_SELECTED)); p = p->tn_Parent)
            ;
        if (p == NULL)
            list[i++] = n;
    }
    *count = i;
    return list;
}

static void RemoveSelected(void)
{
    struct TreeNode **list;
    uint32 count, i;
    char num[20];

    if ((list = Collect(NULL, &count)) == NULL)
        return;
    for (i = 0; i < count; i++)
        if (InSdk(list[i]))
        {
            free(list);
            Status("The SDK folder is read-only%s%s", "", "");
            return;
        }
    for (i = 0; i < count; i++)
        TreeRemove(tree, win, list[i]);
    free(list);
    snprintf(num, sizeof(num), "%lu", (unsigned long)count);
    Status("Removed %s %s", num, count == 1 ? "entry" : "entries");
}

/* Whether n is still in the tree (a context menu's node may be gone). */
static BOOL Exists(struct TreeNode *where, struct TreeNode *n)
{
    struct TreeNode *c;

    for (c = where->tn_First; c != NULL; c = c->tn_Next)
        if (c == n || Exists(c, n))
            return TRUE;
    return FALSE;
}

static struct TreeNode *Root(void)
{
    struct TreeNode *root = NULL;

    IIntuition->GetAttr(TREEA_Root, tree, (uint32 *)&root);
    return root;
}

/* What the labels show, as an IDE would: folders bold; a file's state in
   version control by colour (modified blue, added green), a file with
   compile errors red and underlined, generated files italic, and the file
   open in the editor with the screen's highlight pen. */
enum {F_PLAIN, F_MODIFIED, F_ADDED, F_ERRORS, F_GENERATED, F_OPEN};

static struct TreeNode *AddFile(struct TreeNode *parent, struct TreeNode *after, const char *name,
    BOOL folder, int state)
{
    static const uint32 colors[] = {TNCOLOR_NONE, 0x2040D0, 0x208030, 0xD02020, TNCOLOR_NONE, TNCOLOR_NONE};
    static const uint32 styles[] = {0, 0, 0, FSF_UNDERLINED, FSF_ITALIC, 0};

    serial++;
    return TreeInsert(tree, win, parent, after, TRNA_Label, name, TRNA_Drawer, folder,
        TRNA_UserData, serial,
        TRNA_Image, IconFor(name, folder),
        TRNA_Style, folder ? FSF_BOLD : styles[state],
        TRNA_Color, folder ? TNCOLOR_NONE : colors[state],
        TRNA_Pen, !folder && state == F_OPEN ? HIGHLIGHTTEXTPEN : -1, TAG_DONE);
}

/* A new folder or file from the buttons and the context menu. */
static struct TreeNode *AddEntry(struct TreeNode *parent, BOOL folder)
{
    char name[64];

    snprintf(name, sizeof(name), folder ? "New folder %d" : "newfile%d.c", serial + 1);
    return AddFile(parent, TREE_SORTED, name, folder, folder ? F_PLAIN : F_ADDED);
}

/* A folder opened for the first time: its entries, as if read from disk. */
static void Expand(struct TreeNode *n)
{
    static const struct {const char *folder, *name; BOOL isfolder; int state;} files[] =
    {
        {"src", "gui", TRUE, 0}, {"src", "net", TRUE, 0},
        {"src", "main.c", FALSE, F_OPEN}, {"src", "project.c", FALSE, F_MODIFIED},
        {"src", "parser.c", FALSE, F_ERRORS}, {"src", "export.c", FALSE, F_ADDED},
        {"include", "main.h", FALSE, F_PLAIN}, {"include", "project.h", FALSE, F_MODIFIED},
        {"include", "parser.h", FALSE, F_PLAIN}, {"include", "version.h", FALSE, F_GENERATED},
        {"SDK (read-only)", "Autodocs", TRUE, 0}, {"SDK (read-only)", "Include", TRUE, 0},
        {"SDK (read-only)", "README", FALSE, F_PLAIN},
        {"gui", "window.c", FALSE, F_PLAIN}, {"gui", "menus.c", FALSE, F_MODIFIED},
        {"gui", "prefs.c", FALSE, F_PLAIN},
        {"net", "http.c", FALSE, F_PLAIN}, {"net", "socket.c", FALSE, F_ERRORS},
    };
    char name[64];
    unsigned i, found = 0;

    IIntuition->SetGadgetAttrs((struct Gadget *)tree, win, NULL, TREEA_Quiet, TRUE, TAG_DONE);
    for (i = 0; i < sizeof(files) / sizeof(files[0]); i++)
        if (strcmp(files[i].folder, (const char *)n->tn_Label) == 0)
        {
            AddFile(n, TREE_SORTED, files[i].name, files[i].isfolder, files[i].state);
            found++;
        }
    if (found == 0)
    {
        /* Any other folder: a few modules. */
        for (i = 0; i < 2; i++)
        {
            snprintf(name, sizeof(name), "module%d.c", serial + 1);
            AddFile(n, TREE_SORTED, name, FALSE, i == 0 ? F_PLAIN : F_MODIFIED);
            snprintf(name, sizeof(name), "module%d.h", serial);
            AddFile(n, TREE_SORTED, name, FALSE, F_PLAIN);
        }
    }
    IIntuition->SetGadgetAttrs((struct Gadget *)tree, win, NULL, TREEA_Quiet, FALSE, TAG_DONE);
}

static void Rename(struct TreeNode *n)
{
    char name[300];

    if (n == NULL)
        return;
    if (InSdk(n))
    {
        Status("The SDK folder is read-only%s%s", "", "");
        return;
    }
    snprintf(name, sizeof(name), "%s (renamed, with a longer label)", n->tn_Label);
    TreeSetNode(tree, win, n, TRNA_Label, name, TAG_DONE);
}

static void Event(const struct TreeEvent *e)
{
    uint32 ev = e->te_Event;
    struct TreeNode *n = e->te_Node, *target = e->te_Target;
    char name[100], tname[100], what[40];

    /* Copied: the node may be gone after the action. */
    snprintf(name, sizeof(name), "%s", NodeName(n));
    snprintf(tname, sizeof(tname), "%s", NodeName(target));
    switch (ev)
    {
    case TREEV_EXPAND:
        if (n != NULL)
            Expand(n);
        break;
    case TREEV_DROPOUT:
        /* Dragged out of the tree (TREEA_DragOut): an application would
           look up its own gadget under te_X, te_Y; this one names it. */
        if (n != NULL)
        {
            struct TreeNode **list;
            struct Gadget *g = (struct Gadget *)status;
            uint32 count = 0;
            char where[60];

            if ((list = Collect(e, &count)) == NULL)
                return;
            free(list);
            if (e->te_X >= g->LeftEdge && e->te_X < g->LeftEdge + g->Width &&
                e->te_Y >= g->TopEdge && e->te_Y < g->TopEdge + g->Height)
                snprintf(where, sizeof(where), "onto the status bar");
            else
                snprintf(where, sizeof(where), "outside the tree at %ld,%ld", (long)e->te_X, (long)e->te_Y);
            snprintf(tname, sizeof(tname), "%lu %s", (unsigned long)count, count == 1 ? "entry" : "entries");
            Status("Dragged %s %s", tname, where);
        }
        return;
    case TREEV_DROP:
        if (n == NULL)
            return;
        {
            struct TreeNode **list;
            uint32 count = 0, i;

            /* Into a drawer whose entries were never asked for: the
               entries come with them when it is opened. */
            if ((list = Collect(e, &count)) == NULL)
                return;
            /* Open a loaded target first: an entry moved into a closed
               drawer leaves the selection. */
            if (target != NULL && (target->tn_Flags & TNF_LOADED) && !(target->tn_Flags & TNF_OPEN))
                TreeSetNode(tree, win, target, TRNA_Open, TRUE, TAG_DONE);
            for (i = 0; i < count; i++)
                if (target != NULL && !(target->tn_Flags & TNF_LOADED))
                    TreeRemove(tree, win, list[i]);
                else if (TreeMove(tree, win, list[i], target, TREE_SORTED))
                    TreeMakeVisible(tree, win, list[i]);
            free(list);
            if (count != 1)
                snprintf(name, sizeof(name), "%lu entries", (unsigned long)count);
        }
        Status("Dropped %s onto %s", name, tname);
        return;
    case TREEV_SELECT:
        {
            uint32 count = 0;

            IIntuition->GetAttr(TREEA_NumSelected, tree, &count);
            snprintf(what, sizeof(what), "%lu selected (code %lu)", (unsigned long)count, (unsigned long)lastcode);
            Status("%s, current %s", what, name);
        }
        return;
    case TREEV_ACTIVATE:
        /* A double-click on a drawer opens it, as the right cursor key. */
        if (n != NULL && (n->tn_Flags & TNF_DRAWER) && (ev = TreeKey(tree, win, 0x4E, 0)) != TREEV_NONE)
        {
            struct TreeEvent k = {ev, n, NULL, 0, 0, 0};

            Event(&k);
            return;
        }
        ev = TREEV_ACTIVATE;
        break;
    }
    snprintf(what, sizeof(what), "%s (code %lu)", EventName(ev), (unsigned long)lastcode);
    Status("Event %s: %s", what, name);
}

/* Nothing may be dropped into the read-only SDK folder or dragged out of
   it (to try the hook; it runs on the input task, so it only reads the
   tree and calls no method of it). */
static uint32 DropFunc(struct Hook *hook, Object *o, struct TreeDropMsg *msg)
{
    struct TreeNode *n;

    if (msg->tdm_Target != NULL && InSdk(msg->tdm_Target))
        return FALSE;
    if (msg->tdm_DragId == 0)
        return !InSdk(msg->tdm_Source);
    for (n = TreeNextDraggedIn(msg->tdm_Root, msg->tdm_DragId, NULL); n != NULL;
         n = TreeNextDraggedIn(msg->tdm_Root, msg->tdm_DragId, n))
        if (InSdk(n))
            return FALSE;
    return TRUE;
}

static struct Hook drophook = {{NULL, NULL}, (HOOKFUNC)DropFunc, NULL, NULL};

/* Intuition's input task: only TreeNodeAt(), nothing that may wait. */
static uint32 ContextFunc(struct Hook *hook, struct Window *w, struct ContextMenuMsg *msg)
{
    uint32 where = TREEHIT_OUTSIDE;
    struct TreeNode *n;

    if (msg->State != CM_QUERY)
        return 0;
    n = TreeNodeAt(tree, w->MouseX, w->MouseY, &where);
    hookcalls++;
    hookwhere = where;
    hooknode = n;
    msg->Menu = NULL;
    msg->Context = NULL;
    if (where == TREEHIT_NODE || where == TREEHIT_ROOT)
    {
        msg->Menu = ctxmenu;
        msg->Context = n;
    }
    return 0;
}

static struct Hook ctxhook = {{NULL, NULL}, (HOOKFUNC)ContextFunc, NULL, NULL};

static Object *MenuItem(const char *label, uint32 id)
{
    return (Object *)IIntuition->NewObject(NULL, "menuclass", MA_Type, T_ITEM, MA_Label, label, MA_ID, id, TAG_DONE);
}

static Object *MakeContextMenu(void)
{
    Object *strip, *title;

    if ((strip = (Object *)IIntuition->NewObject(NULL, "menuclass", MA_Type, T_ROOT, TAG_DONE)) == NULL)
        return NULL;
    if ((title = (Object *)IIntuition->NewObject(NULL, "menuclass", MA_Type, T_MENU, MA_Label, "Tree", TAG_DONE)) != NULL)
    {
        IIntuition->SetAttrs(strip, MA_AddChild, title, TAG_DONE);
        IIntuition->SetAttrs(title, MA_AddChild, MenuItem("New folder", CTX_NEWDRAWER), TAG_DONE);
        IIntuition->SetAttrs(title, MA_AddChild, MenuItem("Rename", CTX_RENAME), TAG_DONE);
        IIntuition->SetAttrs(title, MA_AddChild, MenuItem("Delete", CTX_DELETE), TAG_DONE);
        IIntuition->SetAttrs(title, MA_AddChild, MenuItem("Select none", CTX_NONE), TAG_DONE);
    }
    return strip;
}

static void ContextPick(uint32 id, struct TreeNode *n)
{
    char name[100];

    if (n != NULL && !Exists(Root(), n))
    {
        Status("The entry is gone%s%s", "", "");
        return;
    }
    snprintf(name, sizeof(name), "%s", NodeName(n));
    /* On the selection if the entry is in it, else on just the entry. */
    if (n != NULL && !(n->tn_Flags & TNF_SELECTED))
        TreeSelect(tree, win, n, TREESEL_ONLY);
    switch (id)
    {
    case CTX_NEWDRAWER:
        /* Not into a drawer that has not got its entries yet. */
        if (InSdk(n))
        {
            Status("The SDK folder is read-only%s%s", "", "");
            return;
        }
        if (n == NULL || (n->tn_Flags & (TNF_DRAWER | TNF_LOADED)) == (TNF_DRAWER | TNF_LOADED))
        {
            struct TreeNode *c = AddEntry(n, TRUE);

            if (c != NULL)
                TreeMakeVisible(tree, win, c);
        }
        break;
    case CTX_RENAME:
        Rename(n);
        break;
    case CTX_DELETE:
        if (n != NULL)
        {
            RemoveSelected();
            return;
        }
        break;
    case CTX_NONE:
        TreeSelect(tree, win, NULL, TREESEL_CLEAR);
        break;
    }
    Status("Context menu on %s%s", name, "");
}

/* The project: three folders, five files and one long name. */
static void Fill(void)
{
    AddFile(NULL, TREE_SORTED, "include", TRUE, F_PLAIN);
    sdk = AddFile(NULL, TREE_SORTED, "SDK (read-only)", TRUE, F_PLAIN);
    AddFile(NULL, TREE_SORTED, "src", TRUE, F_PLAIN);
    AddFile(NULL, TREE_SORTED, "build.log", FALSE, F_GENERATED);
    AddFile(NULL, TREE_SORTED, "CHANGES.md", FALSE, F_MODIFIED);
    AddFile(NULL, TREE_SORTED, "makefile", FALSE, F_OPEN);
    AddFile(NULL, TREE_SORTED, "README.md", FALSE, F_ADDED);
    AddFile(NULL, TREE_SORTED, "version.c", FALSE, F_ERRORS);
    AddFile(NULL, TREE_LAST, "a_source_file_with_a_long_name_to_show_the_horizontal_scroller.c", FALSE, F_PLAIN);
}

static BOOL HasArg(int argc, char **argv, const char *name)
{
    int i;

    for (i = 1; i < argc; i++)
        if (strcasecmp(argv[i], name) == 0)
            return TRUE;
    return FALSE;
}

/* projectexplorerdemo [PALETTE] [SINGLE]: PALETTE opens the window on an 8-bit screen of its own. */
int main(int argc, char **argv)
{
    struct Screen *scr = NULL;
    Class *cl;
    Object *wobj;
    uint32 sigmask = 0, result, code;
    BOOL done = FALSE;
    struct TreeNode *sel;
    char text[120];

    if ((cl = InitProjectExplorerClass()) == NULL)
        return 20;
    if (HasArg(argc, argv, "PALETTE"))
    {
        /* SA_LikeWorkbench would take the Workbench's depth: a mode of 8 bits. */
        static uint16 pens[] = {(uint16)~0};
        uint32 id = IGraphics->BestModeID(BIDTAG_Depth, 8, BIDTAG_NominalWidth, 1024,
            BIDTAG_NominalHeight, 768, TAG_DONE);

        if (id != INVALID_ID)
            scr = IIntuition->OpenScreenTags(NULL, SA_DisplayID, id, SA_Depth, 8,
                SA_Width, 1024, SA_Height, 768, SA_Pens, pens, SA_SharePens, TRUE,
                SA_Title, "ProjectExplorer palette screen", SA_ShowTitle, TRUE, TAG_DONE);
    }
    if (HasArg(argc, argv, "PALETTE") && scr == NULL)
    {
        printf("projectexplorerdemo: could not open an 8-bit screen\n");
        FreeProjectExplorerClass();
        return 20;
    }
    ctxmenu = MakeContextMenu();
    tree = (Object *)IIntuition->NewObject(cl, NULL, GA_ID, GID_TREE, GA_RelVerify, TRUE,
        TREEA_DropHook, &drophook,
        TREEA_DragOut, TRUE,
        TREEA_MultiSelect, !HasArg(argc, argv, "SINGLE"), TAG_DONE);
    wobj = WindowObject,
        WA_Title, "ProjectExplorer demo",
        WA_CloseGadget, TRUE,
        WA_DragBar, TRUE,
        WA_DepthGadget, TRUE,
        WA_SizeGadget, TRUE,
        WA_Activate, TRUE,
        WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_RAWKEY | IDCMP_GADGETUP | IDCMP_EXTENDEDMOUSE | IDCMP_MENUPICK,
        WA_ContextMenuHook, &ctxhook,
        WINDOW_BuiltInScroll, TRUE,
        WINDOW_Position, WPOS_CENTERSCREEN,
        scr != NULL ? WA_CustomScreen : TAG_IGNORE, scr,
        WINDOW_Layout, VLayoutObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_AddChild, tree,
                CHILD_MinWidth, 220,
                CHILD_MinHeight, 200,
                LAYOUT_AddChild, VLayoutObject,
                    LAYOUT_AddChild, ButtonObject, GA_ID, GID_NEWDRAWER, GA_RelVerify, TRUE, GA_Text, "New folder", End,
                    LAYOUT_AddChild, ButtonObject, GA_ID, GID_NEWITEM, GA_RelVerify, TRUE, GA_Text, "New file", End,
                    LAYOUT_AddChild, ButtonObject, GA_ID, GID_RENAME, GA_RelVerify, TRUE, GA_Text, "Rename", End,
                    LAYOUT_AddChild, ButtonObject, GA_ID, GID_REMOVE, GA_RelVerify, TRUE, GA_Text, "Remove", End,
                    LAYOUT_AddChild, ButtonObject, GA_ID, GID_FILL, GA_RelVerify, TRUE, GA_Text, "Add 200 files", End,
                    LAYOUT_AddChild, ButtonObject, GA_ID, GID_CLEAR, GA_RelVerify, TRUE, GA_Text, "Clear", End,
                End,
                CHILD_WeightedWidth, 0,
            End,
            LAYOUT_AddChild, status = ButtonObject, GA_ID, GID_STATUS, GA_ReadOnly, TRUE,
                GA_Text, "Right-click for the context menu", End,
            CHILD_WeightedHeight, 0,
        End,
    End;
    if (tree == NULL || wobj == NULL || (win = (struct Window *)IIntuition->IDoMethod(wobj, WM_OPEN)) == NULL)
    {
        printf("projectexplorerdemo: could not open the window\n");
        if (wobj != NULL)
            IIntuition->DisposeObject(wobj);
        else if (tree != NULL)
            IIntuition->DisposeObject(tree);
        if (ctxmenu != NULL)
            IIntuition->DisposeObject(ctxmenu);
        FreeProjectExplorerClass();
        if (scr != NULL)
            IIntuition->CloseScreen(scr);
        return 20;
    }
    {
        /* The tree's font is the screen's DrawInfo font (no GA_TextAttr). */
        struct DrawInfo *dri = IIntuition->GetScreenDrawInfo(win->WScreen);

        MakeIcons(dri != NULL && dri->dri_Font != NULL ? dri->dri_Font->tf_YSize : 8);
        if (dri != NULL)
            IIntuition->FreeScreenDrawInfo(win->WScreen, dri);
    }
    Fill();
    snprintf(text, sizeof(text), "Screen depth %lu. Right-click for the context menu",
        (unsigned long)IGraphics->GetBitMapAttr(win->WScreen->RastPort.BitMap, BMA_DEPTH));
    Status("%s%s", text, "");
    IIntuition->GetAttr(WINDOW_SigMask, wobj, &sigmask);
    while (!done)
    {
        IExec->Wait(sigmask | SIGBREAKF_CTRL_C);
        while ((result = IIntuition->IDoMethod(wobj, WM_HANDLEINPUT, &code)) != WMHI_LASTMSG)
        {
            switch (result & WMHI_CLASSMASK)
            {
            case WMHI_CLOSEWINDOW:
                done = TRUE;
                break;
            case WMHI_RAWKEY:
                if ((result & WMHI_KEYMASK) == 0x45)
                    done = TRUE;
                else
                {
                    struct TreeEvent k = {TREEV_NONE, NULL, NULL, 0, 0, 0};
                    uint32 qual = 0;

                    IIntuition->GetAttr(WINDOW_Qualifier, wobj, &qual);
                    if ((k.te_Event = TreeKey(tree, win, result & WMHI_KEYMASK, qual)) != TREEV_NONE)
                    {
                        IIntuition->GetAttr(TREEA_EventNode, tree, (uint32 *)&k.te_Node);
                        Event(&k);
                    }
                }
                break;
            case WMHI_GADGETUP:
                sel = NULL;
                IIntuition->GetAttr(TREEA_Selected, tree, (uint32 *)&sel);
                switch (result & WMHI_GADGETMASK)
                {
                case GID_TREE:
                    {
                        struct TreeEvent ev;

                        lastcode = code;
                        while (TreeGetEvent(tree, win, &ev))
                            Event(&ev);
                    }
                    break;
                case GID_NEWDRAWER:
                case GID_NEWITEM:
                    {
                        struct TreeNode *parent = sel != NULL && (sel->tn_Flags & TNF_DRAWER) ? sel : NULL, *n;

                        if (parent != NULL && !(parent->tn_Flags & TNF_LOADED))
                        {
                            Status("Open the folder first%s%s", "", "");
                            break;
                        }
                        if (InSdk(parent))
                        {
                            Status("The SDK folder is read-only%s%s", "", "");
                            break;
                        }

                        if ((n = AddEntry(parent, (result & WMHI_GADGETMASK) == GID_NEWDRAWER)) != NULL)
                            TreeMakeVisible(tree, win, n);
                    }
                    break;
                case GID_RENAME:
                    Rename(sel);
                    break;
                case GID_REMOVE:
                    RemoveSelected();
                    break;
                case GID_FILL:
                    {
                        int i;

                        IIntuition->SetGadgetAttrs((struct Gadget *)tree, win, NULL, TREEA_Quiet, TRUE, TAG_DONE);
                        for (i = 0; i < 200; i++)
                        {
                            char name[32];

                            snprintf(name, sizeof(name), "generated%03d.c", serial + 1);
                            AddFile(NULL, TREE_SORTED, name, FALSE, F_GENERATED);
                        }
                        IIntuition->SetGadgetAttrs((struct Gadget *)tree, win, NULL, TREEA_Quiet, FALSE, TAG_DONE);
                    }
                    break;
                case GID_CLEAR:
                    sdk = NULL;
                    TreeClear(tree, win, NULL);
                    break;
                }
                break;
            case WMHI_MENUPICK:
                {
                    uint32 mtype = IMT_DEFAULT, id;
                    Object *strip = NULL;
                    APTR context = NULL;

                    IIntuition->GetAttr(WINDOW_MenuType, wobj, &mtype);
                    if (mtype != IMT_CONTEXT_WINDOW)
                        break;
                    IIntuition->GetAttr(WINDOW_MenuAddress, wobj, (uint32 *)&strip);
                    IIntuition->GetAttr(WINDOW_MenuContext, wobj, (uint32 *)&context);
                    if (strip != NULL && (id = IIntuition->IDoMethod(strip, MM_NEXTSELECT, 0, NO_MENU_ID)) != NO_MENU_ID)
                        ContextPick(id, (struct TreeNode *)context);
                }
                break;
            }
        }
        if (hookcalls != shownhookcalls)
        {
            /* What the context menu hook found (it may not print). */
            static const char *wheres[] = {"outside", "node", "root", "busy"};
            char text[100];

            struct TreeNode *hn = hooknode;

            shownhookcalls = hookcalls;
            snprintf(text, sizeof(text), "Hook call %lu: %s, %s", (unsigned long)hookcalls,
                hookwhere < 4 ? wheres[hookwhere] : "?", hn != NULL && Exists(Root(), hn) ? (const char *)hn->tn_Label : "no node");
            Status("%s%s", text, "");
        }
        if (IExec->SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)
            done = TRUE;
    }
    snprintf(text, sizeof(text), "%lu context menu queries, last: where %lu, node %s",
        (unsigned long)hookcalls, (unsigned long)hookwhere, hooknode != NULL ? "set" : "none");
    printf("projectexplorerdemo: %s\n", text);
    /* Here the gadget goes with the window anyway; an application that
       keeps it past WM_CLOSE or iconify gives the palette pens back first. */
    TreeFreePens(tree, win);
    IIntuition->DisposeObject(wobj);
    FreeIcons();                       /* after the tree that drew them */
    if (ctxmenu != NULL)
        IIntuition->DisposeObject(ctxmenu);
    FreeProjectExplorerClass();
    if (scr != NULL)
        IIntuition->CloseScreen(scr);  /* after the gadget: it held pens of it */
    return 0;
}
