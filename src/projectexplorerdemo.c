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

/* The gadget in a ReAction window, for trying it out (multiple selection;
   SINGLE for one). Drawers fill in when first opened; drag entries
   onto drawers (or below the last entry); the context menu works on the
   entry under the pointer; cursor keys and Return work in the window. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <exec/types.h>
#include <dos/dos.h>
#include <graphics/modeid.h>
#include <graphics/displayinfo.h>
#include <intuition/intuition.h>
#include <intuition/menuclass.h>
#include <classes/window.h>
#include <gadgets/layout.h>
#include <gadgets/button.h>
#include <reaction/reaction.h>
#include <reaction/reaction_macros.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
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
static uint32 lastcode = 0;
static uint32 shownhookcalls = 0;  /* WMHI_GADGETUP's code, shown in the status */

/* Set by the context menu hook (input task): no DOS, no allocation. */
static volatile uint32 hookcalls, hookwhere;
static struct TreeNode *volatile hooknode;

static const char *EventName(uint32 ev)
{
    static const char *names[] = {"none", "select", "activate", "expand", "open", "close", "drop"};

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

static struct TreeNode *AddEntry(struct TreeNode *parent, BOOL drawer)
{
    char name[64];

    static const uint32 styles[] = {0, FSF_ITALIC, FSF_UNDERLINED, 0, 0, FSF_BOLD | FSF_ITALIC};
    static const uint32 colors[] = {TNCOLOR_NONE, TNCOLOR_NONE, TNCOLOR_NONE, 0xD02020, TNCOLOR_NONE, 0x2040D0};
    int k;

    serial++;
    snprintf(name, sizeof(name), drawer ? "Drawer %d" : "icon%d.info", serial);
    /* Drawers bold; icons try the other styles and colours in turn. */
    k = serial % 6;
    return TreeInsert(tree, win, parent, TREE_SORTED, TRNA_Label, name, TRNA_Drawer, drawer,
        TRNA_UserData, serial,
        TRNA_Style, drawer ? FSF_BOLD : styles[k],
        TRNA_Color, drawer ? TNCOLOR_NONE : colors[k],
        TRNA_Pen, !drawer && k == 4 ? HIGHLIGHTTEXTPEN : -1, TAG_DONE);
}

/* A drawer opened for the first time: its children. */
static void Expand(struct TreeNode *n)
{
    int i;

    IIntuition->SetGadgetAttrs((struct Gadget *)tree, win, NULL, TREEA_Quiet, TRUE, TAG_DONE);
    for (i = 0; i < 2; i++)
        AddEntry(n, TRUE);
    for (i = 0; i < 4; i++)
        AddEntry(n, FALSE);
    IIntuition->SetGadgetAttrs((struct Gadget *)tree, win, NULL, TREEA_Quiet, FALSE, TAG_DONE);
}

static void Rename(struct TreeNode *n)
{
    char name[300];

    if (n == NULL)
        return;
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
            struct TreeEvent k = {ev, n, NULL, 0};

            Event(&k);
            return;
        }
        ev = TREEV_ACTIVATE;
        break;
    }
    snprintf(what, sizeof(what), "%s (code %lu)", EventName(ev), (unsigned long)lastcode);
    Status("Event %s: %s", what, name);
}

/* Allow no drop onto a drawer named "Drawer 1" (to try the hook). */
static uint32 DropFunc(struct Hook *hook, Object *o, struct TreeDropMsg *msg)
{
    return msg->tdm_Target == NULL || strcmp(msg->tdm_Target->tn_Label, "Drawer 1") != 0;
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
        IIntuition->SetAttrs(title, MA_AddChild, MenuItem("New drawer", CTX_NEWDRAWER), TAG_DONE);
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

static void Fill(void)
{
    int i;

    for (i = 0; i < 3; i++)
        AddEntry(NULL, TRUE);
    for (i = 0; i < 5; i++)
        AddEntry(NULL, FALSE);
    TreeInsert(tree, win, NULL, TREE_LAST, TRNA_Label,
        "An entry with a long label, to show the horizontal scroller.info", TAG_DONE);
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
                    LAYOUT_AddChild, ButtonObject, GA_ID, GID_NEWDRAWER, GA_RelVerify, TRUE, GA_Text, "New drawer", End,
                    LAYOUT_AddChild, ButtonObject, GA_ID, GID_NEWITEM, GA_RelVerify, TRUE, GA_Text, "New icon", End,
                    LAYOUT_AddChild, ButtonObject, GA_ID, GID_RENAME, GA_RelVerify, TRUE, GA_Text, "Rename", End,
                    LAYOUT_AddChild, ButtonObject, GA_ID, GID_REMOVE, GA_RelVerify, TRUE, GA_Text, "Remove", End,
                    LAYOUT_AddChild, ButtonObject, GA_ID, GID_FILL, GA_RelVerify, TRUE, GA_Text, "Add 200", End,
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
                    struct TreeEvent k = {TREEV_NONE, NULL, NULL, 0};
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
                            Status("Open the drawer first%s%s", "", "");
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
                            AddEntry(NULL, i % 10 == 0);
                        IIntuition->SetGadgetAttrs((struct Gadget *)tree, win, NULL, TREEA_Quiet, FALSE, TAG_DONE);
                    }
                    break;
                case GID_CLEAR:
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
    if (ctxmenu != NULL)
        IIntuition->DisposeObject(ctxmenu);
    FreeProjectExplorerClass();
    if (scr != NULL)
        IIntuition->CloseScreen(scr);  /* after the gadget: it held pens of it */
    return 0;
}
