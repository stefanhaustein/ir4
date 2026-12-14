/* dolce.c - Native Amiga Intuition IDE launcher & console host for PASTA/80
 *
 * Architecture:
 *   - Opens a single Intuition Window and renders a fast ANSI/VT character grid
 *     directly into Window->RPort via ROM-resident graphics.library (no CONU_STANDARD
 *     console.device attachment).
 *   - Translates IDCMP_RAWKEY events via headless console.device (CONU_LIBRARY = -1)
 *     RawKeyConvert using the system keymap.
 *   - Exposes a private AmigaDOS FileHandle (fh_Type = pkt_port, NP_ConsoleTask = pkt_port)
 *     and runs the PANO.TMP IDE build/run loop (C:pano --ide --hybrid -> C:pasta80 ->
 *     C:ir4c -> user executable, or one-off -c "<cmd>") via a CreateNewProc(NP_Cli)
 *     helper with NIL: streams (zero extra CON: windows) and a 64 KB CLI stack.
 *   - Parses one-way OSC 777 menu registrations and OSC 2 window title updates
 *     to drive native 2-byte-aligned Intuition SetMenuStrip pull-down menus.
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "amiga_os.h"

/* Compile-time 68k AmigaOS struct layout assertions */
typedef char chk_msg[(sizeof(struct Message) == 20) ? 1 : -1];
typedef char chk_io[(sizeof(struct IOStdReq) == 48) ? 1 : -1];
typedef char chk_tr[(sizeof(struct TimeRequest) == 40) ? 1 : -1];
typedef char chk_it[(sizeof(struct IntuiText) == 20 && offsetof(struct IntuiText, LeftEdge) == 4) ? 1 : -1];
typedef char chk_mi[(offsetof(struct MenuItem, MutualExclude_hi) == 14 &&
                     offsetof(struct MenuItem, ItemFill_hi) == 18 &&
                     offsetof(struct MenuItem, SubItem_hi) == 28 &&
                     offsetof(struct MenuItem, NextSelect) == 32) ? 1 : -1];
typedef char chk_mn[(offsetof(struct Menu, MenuName_hi) == 14 &&
                     offsetof(struct Menu, FirstItem_hi) == 18 &&
                     offsetof(struct Menu, BeatY) == 28) ? 1 : -1];
typedef char chk_bd[(sizeof(struct Border) == 16 &&
                     offsetof(struct Border, XY) == 8 &&
                     offsetof(struct Border, NextBorder) == 12) ? 1 : -1];

/* LVO bridges from amicon_sys.ir4 */
extern APTR ami_openlib(const char *name, long ver);
extern void ami_closelib(APTR lib);
extern APTR ami_allocmem(long bytes, long flags);
extern void ami_freemem(APTR ptr, long bytes);
extern APTR ami_findtask(const char *name);
extern long ami_allocsig(long sig);
extern void ami_freesig(long sig);
extern void ami_signal(APTR task, long sigs);
extern unsigned long ami_wait(unsigned long mask);
extern APTR ami_getmsg(struct MsgPort *port);
extern void ami_putmsg(struct MsgPort *port, struct Message *msg);
extern void ami_replymsg(struct Message *msg);
extern long ami_opendev(const char *name, long unit, APTR ior, long flags);
extern void ami_closedev(APTR ior);
extern void ami_sendio(APTR ior);
extern void ami_abortio(APTR ior);
extern long ami_waitio(APTR ior);
extern long ami_rawkeyconvert(APTR con_dev, struct InputEvent *ie, char *buf, long len, APTR keymap);
extern struct Window *ami_openwindow(APTR intbase, struct NewWindow *nw);
extern void ami_closewindow(APTR intbase, struct Window *win);
extern long ami_setmenustrip(APTR intbase, struct Window *win, struct Menu *menu);
extern void ami_clearmenustrip(APTR intbase, struct Window *win);
extern void ami_sizewindow(APTR intbase, struct Window *win, long dx, long dy);
extern void ami_wintofront(APTR intbase, struct Window *win);
extern void ami_activatewin(APTR intbase, struct Window *win);
extern void ami_setwintitle(APTR intbase, struct Window *win, const char *wtitle);
extern long ami_addgadget(APTR intbase, struct Window *win, APTR gad, long pos);
extern long ami_removegadget(APTR intbase, struct Window *win, APTR gad);
extern void ami_refreshgadgets(APTR intbase, APTR gads, struct Window *win, APTR req);
extern void ami_refreshwinframe(APTR intbase, struct Window *win);
extern long ami_millis(void);
extern void ami_gfx_text(APTR gfxbase, APTR rp, const char *s, long count);
extern void ami_gfx_move(APTR gfxbase, APTR rp, long x, long y);
extern void ami_gfx_rectfill(APTR gfxbase, APTR rp, long x1, long y1, long x2, long y2);
extern void ami_gfx_setapen(APTR gfxbase, APTR rp, long pen);
extern void ami_gfx_setbpen(APTR gfxbase, APTR rp, long pen);
extern void ami_gfx_setdrmd(APTR gfxbase, APTR rp, long mode);
extern long ami_gfx_readpixel(APTR gfxbase, APTR rp, long x, long y);
extern void ami_gfx_scrollraster(APTR gfxbase, APTR rp, int dx, int dy, int xmin, int ymin, int xmax, int ymax);
extern long ami_dos_open(APTR dosbase, const char *name, long mode);
extern long ami_dos_close(APTR dosbase, long fh);
extern APTR ami_allocdosobj(APTR dosbase, long type, APTR tags);
extern void ami_freedosobj(APTR dosbase, long type, APTR ptr);
extern void ami_cacheclearu(void);
extern APTR ami_createnewproc(APTR dosbase, const ULONG *tags);
extern long ami_dup_curdir(APTR dosbase);
extern void ami_dos_unlock(APTR dosbase, long lock);

extern int sysargc(void);
extern int sysargv(int idx, char *buf, int max);

#define IN_RING_SIZE   512
#define LINE_BUF_SIZE  256
#define OSC_BUF_SIZE   256
#define MAX_MENUS      8
#define MAX_ITEMS      32
#define MAX_COLS       128
#define MAX_ROWS       64
#define CSI_MAX_PARAMS 8

#define WFLG_SIZEBRIGHT    0x00000010UL
#define WFLG_SIZEBBOTTOM   0x00000020UL
#define WFLG_NOCAREREFRESH 0x00020000UL

/* AmigaOS 68k struct MsgPort (34 bytes, 2-byte aligned) */
#define MP_SIZE     34
#define MP_TYPE     8
#define MP_FLAGS    14
#define MP_SIGBIT   15
#define MP_SIGTASK  16
#define MP_MSGLIST  20

/* AmigaOS 68k struct Window byte offsets */
#define WIN_WIDTH        8
#define WIN_HEIGHT       10
#define WIN_MINWIDTH     16
#define WIN_MINHEIGHT    18
#define WIN_FLAGS        24
#define WIN_MENUSTRIP    28
#define WIN_RPORT        50
#define WIN_BORDERLEFT   54
#define WIN_BORDERTOP    55
#define WIN_BORDERRIGHT  56
#define WIN_BORDERBOTTOM 57
#define WIN_BORDERRPORT  58
#define WIN_FIRSTGADGET  62
#define WIN_USERPORT     86
#define WIN_DETAILPEN    98
#define WIN_BLOCKPEN     99
#define WIN_IFONT        128

/* AmigaOS 68k struct NewWindow (48 bytes) */
#define NW_SIZE       48
#define NW_WIDTH      4
#define NW_HEIGHT     6
#define NW_DETAILPEN  8
#define NW_BLOCKPEN   9
#define NW_IDCMPFLAGS 10
#define NW_FLAGS      14
#define NW_TITLE      26
#define NW_MINWIDTH   38
#define NW_MINHEIGHT  40
#define NW_MAXWIDTH   42
#define NW_MAXHEIGHT  44
#define NW_TYPE       46

typedef struct {
    int  menu_idx;
    char label[32];
    char shortcut[16];
    int  shortcut_len;
    char comm_key;
    struct MenuItem mi;
    struct IntuiText it;
} HostMenuItem;

typedef struct {
    char title[20];
    struct Menu m;
    int item_count;
} HostMenu;

static APTR g_intbase = NULL;
static APTR g_gfxbase = NULL;
static APTR g_dosbase = NULL;
static struct Window *g_win = NULL;
static APTR g_rp = NULL;
static struct MsgPort *g_win_port = NULL;
static struct MsgPort *g_pkt_port = NULL;
static struct MsgPort *g_io_port = NULL;
static struct IOStdReq *g_con_req = NULL;
static struct TimeRequest *g_tmr_req = NULL;
static int g_con_open = 0;
static int g_tmr_open = 0;
static APTR g_sig_port = NULL;

/* Optional automated test key/menu injection (--keys ^B^X or @M,I) */
static UBYTE g_auto_keys[64];
static int g_auto_len = 0;
static int g_auto_pos = 0;
static int g_auto_armed = 0;

/* Input ring buffer */
static UBYTE g_in_ring[IN_RING_SIZE];
static int g_in_head = 0;
static int g_in_tail = 0;
static int g_raw_mode = 0;
static int g_closing = 0;
static int g_closed = 0;

/* Pending ACTION_READ / ACTION_WAIT_CHAR state */
static struct DosPacket *g_pending_read = NULL;
static struct DosPacket *g_pending_wait = NULL;
static int g_tmr_active = 0;
static char g_line_buf[LINE_BUF_SIZE];
static int g_line_len = 0;

/* Terminal character/attribute grid & RastPort state */
static char  g_cells[MAX_ROWS][MAX_COLS];
static UBYTE g_attrs[MAX_ROWS][MAX_COLS];
static int   g_cols = 77;
static int   g_rows = 29;
static int   g_font_w = 8;
static int   g_font_h = 8;
static int   g_font_base = 6;
static int   g_origin_x = 4;
static int   g_origin_y = 11;
static int   g_inner_w = 616;
static int   g_inner_h = 232;
static int   g_cx = 0;
static int   g_cy = 0;
static int   g_wrap_pending = 0;
static UBYTE g_fg_pen = 1;
static UBYTE g_bg_pen = 0;
static int   g_rev_vid = 0;
static UBYTE g_eff_attr = 0x01;
static int   g_cur_vis = 1;
static int   g_cur_drawn = 0;
static int   g_cur_dx = 0;
static int   g_cur_dy = 0;
static int   g_rp_apen = -1;
static int   g_rp_bpen = -1;
static int   g_rp_drmd = -1;
static int   g_last_snap_w = 0;
static int   g_last_snap_h = 0;

/* Stream parser state: 0=NORM, 1=ESC, 2=CSI, 3=OSC, 4=OSC_ESC */
#define ST_NORM    0
#define ST_ESC     1
#define ST_CSI     2
#define ST_OSC     3
#define ST_OSC_ESC 4

static int  g_term_state = ST_NORM;
static int  g_csi_params[CSI_MAX_PARAMS];
static int  g_csi_nparam = 0;
static int  g_csi_cur = 0;
static int  g_csi_have_dig = 0;
static char g_csi_priv = 0;
static char g_osc_buf[OSC_BUF_SIZE];
static int  g_osc_len = 0;
static char g_status_text[128];
static int  g_modal = 0;

/* One-way OSC 777 menu & window title state */
static HostMenu g_menus[MAX_MENUS];
static HostMenuItem g_items[MAX_ITEMS];
static int g_num_menus = 0;
static int g_num_items = 0;
static int g_menu_attached = 0;
static char g_win_title[128] = "Dolce";

/* Right-border PageUp / PageDown gadgets (stacked above WFLG_SIZEGADGET) */
#define GAD_ID_UP    1
#define GAD_ID_DOWN  2
#define SCROLL_BTN_H 11

static UBYTE g_gad_up[GAD_SIZE];
static UBYTE g_gad_down[GAD_SIZE];
static WORD  g_bev_tl_xy[6];
static WORD  g_bev_br_xy[6];
static WORD  g_arr_up_xy[20];
static WORD  g_arr_dn_xy[20];
static struct Border g_up_norm[3];
static struct Border g_up_sel[3];
static struct Border g_dn_norm[3];
static struct Border g_dn_sel[3];
static int   g_active_gad = 0;
static int   g_gad_ticks = 0;
static int   g_scroll_init = 0;
static int   g_scroll_attached = 0;

/* Child launcher & DOLCE.CHN / DOLCE.RES chain-loader state */
#define IDE_NONE     0
#define IDE_PANO     1
#define IDE_CHILD    2
#define IDE_CHAIN_R  3
#define IDE_WAIT_KEY 4
#define MAX_CHAIN    8

typedef struct {
    char kind;
    char cmd[96];
    char args[192];
} ChainStep;

static struct FileHandle *g_fh_in = NULL;
static struct FileHandle *g_fh_out = NULL;
static int g_open_fhs = 2;
static struct Message g_launch_msg;
static long g_launch_rc = 0;
static int g_launch_pending = 0;
static APTR g_child_proc = NULL;
static UBYTE g_launch_stub[74];
static ULONG g_sys_tags[15];
static char g_launch_cmd[320];

static int  g_ide_mode = 1;
static int  g_selftest_mode = 0;
static int  g_quiet = 0;
static int  g_ide_state = IDE_NONE;
static int  g_ide_wait = 0;
static char g_init_args[160];

static ChainStep g_chain[MAX_CHAIN];
static int  g_chain_count = 0;
static int  g_chain_idx = 0;
static int  g_chain_failed = 0;
static char g_res_buf[256];
static int  g_res_len = 0;
static int  g_res_written = 0;
static long g_step_t0 = 0;

static void trace_log(const char *msg, long a, long b) {
    FILE *f;
    if (g_auto_len <= 0)
        return;
    f = fopen("DH0:dolce_trace.log", "a");
    if (f) {
        fprintf(f, "%s %ld %ld\n", msg, a, b);
        fclose(f);
    }
}

static void init_list(struct List *l) {
    l->lh_Head = (struct Node *)&l->lh_Tail;
    l->lh_Tail = NULL;
    l->lh_TailPred = (struct Node *)&l->lh_Head;
}

static void wr16(UBYTE *p, int off, UWORD v) {
    *(UWORD *)(p + off) = v;
}
static void wr32(UBYTE *p, int off, ULONG v) {
    *(ULONG *)(p + off) = v;
}
static ULONG rd32(const UBYTE *p, int off) {
    return *(const ULONG *)(p + off);
}
static UWORD rd16(const UBYTE *p, int off) {
    return *(const UWORD *)(p + off);
}

static struct MsgPort *create_port(void) {
    long sig = ami_allocsig(-1L);
    UBYTE *mp;
    if (sig < 0)
        return NULL;
    mp = (UBYTE *)ami_allocmem(MP_SIZE, (long)(MEMF_PUBLIC | MEMF_CLEAR));
    if (!mp) {
        ami_freesig(sig);
        return NULL;
    }
    mp[MP_TYPE] = NT_MSGPORT;
    mp[MP_FLAGS] = PA_SIGNAL;
    mp[MP_SIGBIT] = (UBYTE)sig;
    wr32(mp, MP_SIGTASK, (ULONG)ami_findtask(NULL));
    init_list((struct List *)(mp + MP_MSGLIST));
    return (struct MsgPort *)mp;
}

static void delete_port(struct MsgPort *mp) {
    UBYTE *p = (UBYTE *)mp;
    if (!p)
        return;
    ami_freesig((long)p[MP_SIGBIT]);
    ami_freemem(p, MP_SIZE);
}

static void in_push(UBYTE ch) {
    int nxt = (g_in_head + 1) % IN_RING_SIZE;
    if (nxt != g_in_tail) {
        g_in_ring[g_in_head] = ch;
        g_in_head = nxt;
    }
}

static void in_push_str(const char *s, int len) {
    int i;
    for (i = 0; i < len; i++)
        in_push((UBYTE)s[i]);
}

static int in_avail(void) {
    int d = g_in_head - g_in_tail;
    return (d < 0) ? (d + IN_RING_SIZE) : d;
}

static UBYTE in_pop(void) {
    UBYTE ch = g_in_ring[g_in_tail];
    g_in_tail = (g_in_tail + 1) % IN_RING_SIZE;
    return ch;
}

/* --- Direct graphics.library RastPort renderer --- */

static void update_eff_attr(void) {
    UBYTE fg = g_rev_vid ? g_bg_pen : g_fg_pen;
    UBYTE bg = g_rev_vid ? g_fg_pen : g_bg_pen;
    g_eff_attr = (UBYTE)(((bg & 0x0FU) << 4) | (fg & 0x0FU));
}

static void rp_set_drmd(int mode) {
    if (g_rp_drmd != mode) {
        ami_gfx_setdrmd(g_gfxbase, g_rp, (long)mode);
        g_rp_drmd = mode;
    }
}

static void rp_set_apen(int pen) {
    if (g_rp_apen != pen) {
        ami_gfx_setapen(g_gfxbase, g_rp, (long)pen);
        g_rp_apen = pen;
    }
}

static void rp_set_bpen(int pen) {
    if (g_rp_bpen != pen) {
        ami_gfx_setbpen(g_gfxbase, g_rp, (long)pen);
        g_rp_bpen = pen;
    }
}

static void cursor_xor_cell(int cx, int cy) {
    long x1, y1, x2, y2;
    if (!g_rp || cx < 0 || cx >= g_cols || cy < 0 || cy >= g_rows)
        return;
    x1 = (long)(g_origin_x + cx * g_font_w);
    y1 = (long)(g_origin_y + cy * g_font_h);
    x2 = x1 + (long)g_font_w - 1L;
    y2 = y1 + (long)g_font_h - 1L;
    rp_set_drmd(COMPLEMENT);
    ami_gfx_rectfill(g_gfxbase, g_rp, x1, y1, x2, y2);
}

static void cursor_undraw(void) {
    if (g_cur_drawn) {
        cursor_xor_cell(g_cur_dx, g_cur_dy);
        g_cur_drawn = 0;
    }
}

static void cursor_draw(void) {
    if (g_cur_vis && !g_cur_drawn && g_cx >= 0 && g_cx < g_cols && g_cy >= 0 && g_cy < g_rows) {
        g_cur_dx = g_cx;
        g_cur_dy = g_cy;
        cursor_xor_cell(g_cur_dx, g_cur_dy);
        g_cur_drawn = 1;
    }
}

static void draw_row_span(int row, int c0, int c1, UBYTE attr) {
    rp_set_drmd(JAM2);
    rp_set_apen(attr & 0x0FU);
    rp_set_bpen(attr >> 4);
    ami_gfx_move(g_gfxbase, g_rp,
                 g_origin_x + c0 * g_font_w,
                 g_origin_y + row * g_font_h + g_font_base);
    ami_gfx_text(g_gfxbase, g_rp, g_cells[row] + c0, c1 - c0);
}

static void term_put_span(int row, int col, const char *chars, int len) {
    char *dc;
    UBYTE *da;
    UBYTE attr = g_eff_attr;

    if (!g_rp || row < 0 || row >= g_rows || col < 0 || len <= 0)
        return;
    if (col + len > g_cols)
        len = g_cols - col;
    if (len <= 0)
        return;
    dc = g_cells[row] + col;
    da = g_attrs[row] + col;

    while (len > 0 && *dc == *chars && *da == attr) {
        dc++;
        da++;
        chars++;
        col++;
        len--;
    }
    if (len == 0)
        return;
    while (dc[len - 1] == chars[len - 1] && da[len - 1] == attr)
        len--;

    if (g_cur_drawn && g_cur_dy == row)
        cursor_undraw();
    memcpy(dc, chars, (size_t)len);
    memset(da, attr, (size_t)len);
    draw_row_span(row, col, col + len, attr);
}

static void fill_cells_rect(int r0, int c0, int r1, int c1, UBYTE attr) {
    int r;
    for (r = r0; r <= r1 && r < MAX_ROWS; r++) {
        int len = c1 - c0 + 1;
        if (len > 0) {
            memset(&g_cells[r][c0], ' ', (size_t)len);
            memset(&g_attrs[r][c0], attr, (size_t)len);
        }
    }
}

static void clear_row_range_gfx(int row, int c0, int c1, UBYTE attr) {
    int y1;
    UBYTE bg = (UBYTE)(attr >> 4);
    if (c0 < 0) c0 = 0;
    if (c1 >= g_cols) c1 = g_cols - 1;
    if (row < 0 || row >= g_rows || c0 > c1)
        return;
    while (c0 <= c1 && g_cells[row][c0] == ' ' && (g_attrs[row][c0] >> 4) == bg) {
        g_attrs[row][c0] = attr;
        c0++;
    }
    while (c1 >= c0 && g_cells[row][c1] == ' ' && (g_attrs[row][c1] >> 4) == bg) {
        g_attrs[row][c1] = attr;
        c1--;
    }
    if (c0 > c1)
        return;
    if (g_cur_drawn && g_cur_dy == row)
        cursor_undraw();
    fill_cells_rect(row, c0, row, c1, attr);
    if (!g_rp)
        return;
    rp_set_drmd(JAM2);
    rp_set_apen(bg);
    y1 = g_origin_y + row * g_font_h;
    ami_gfx_rectfill(g_gfxbase, g_rp,
                     g_origin_x + c0 * g_font_w, y1,
                     g_origin_x + (c1 + 1) * g_font_w - 1, y1 + g_font_h - 1);
}

static void clear_interior_gfx(UBYTE attr) {
    if (!g_rp || g_inner_w <= 0 || g_inner_h <= 0)
        return;
    cursor_undraw();
    rp_set_drmd(JAM2);
    rp_set_apen(attr >> 4);
    ami_gfx_rectfill(g_gfxbase, g_rp,
                     g_origin_x, g_origin_y,
                     g_origin_x + g_inner_w - 1,
                     g_origin_y + g_inner_h - 1);
}

static void term_clear_all(UBYTE attr) {
    fill_cells_rect(0, 0, MAX_ROWS - 1, MAX_COLS - 1, attr);
    clear_interior_gfx(attr);
}

static void term_repaint_all(void) {
    int r;
    if (!g_rp)
        return;
    clear_interior_gfx(g_eff_attr);
    for (r = 0; r < g_rows; r++) {
        const UBYTE *ra = g_attrs[r];
        int c = 0;
        while (c < g_cols) {
            UBYTE a = ra[c];
            int start = c++;
            while (c < g_cols && ra[c] == a)
                c++;
            draw_row_span(r, start, c, a);
        }
    }
}

static void term_scroll_lines(int delta) {
    int eff_rows = (g_status_text[0] && g_rows > 1) ? (g_rows - 1) : g_rows;
    int n, r;
    if (delta == 0)
        return;
    cursor_undraw();
    n = (delta > 0) ? delta : -delta;
    if (n >= eff_rows) {
        if (eff_rows == g_rows)
            term_clear_all(g_eff_attr);
        else
            for (r = 0; r < eff_rows; r++)
                clear_row_range_gfx(r, 0, g_cols - 1, g_eff_attr);
        return;
    }
    if (delta > 0) {
        for (r = 0; r < eff_rows - n; r++) {
            memcpy(g_cells[r], g_cells[r + n], (size_t)g_cols);
            memcpy(g_attrs[r], g_attrs[r + n], (size_t)g_cols);
        }
        fill_cells_rect(eff_rows - n, 0, eff_rows - 1, g_cols - 1, g_eff_attr);
    } else {
        for (r = eff_rows - 1; r >= n; r--) {
            memcpy(g_cells[r], g_cells[r - n], (size_t)g_cols);
            memcpy(g_attrs[r], g_attrs[r - n], (size_t)g_cols);
        }
        fill_cells_rect(0, 0, n - 1, g_cols - 1, g_eff_attr);
    }
    if (!g_rp || g_inner_w <= 0 || g_inner_h <= 0)
        return;
    rp_set_drmd(JAM2);
    rp_set_bpen(g_eff_attr >> 4);
    ami_gfx_scrollraster(g_gfxbase, g_rp, 0, delta * g_font_h,
                         g_origin_x, g_origin_y,
                         g_origin_x + g_cols * g_font_w - 1,
                         g_origin_y + eff_rows * g_font_h - 1);
    g_rp_apen = -1;
    g_rp_drmd = -1;
}

static void term_scroll_up(void) {
    term_scroll_lines(1);
}

static void draw_status_bar(void);

static void term_linefeed(void) {
    if (g_cy + 1 < g_rows) {
        g_cy++;
    } else {
        g_cy = g_rows - 1;
        term_scroll_up();
    }
}

static int snap_window_to_grid(void) {
    UBYTE *wp = (UBYTE *)g_win;
    const UBYTE *rp;
    const UBYTE *fp;
    int fw, fh, w, h, bw, bh, min_w, min_h, iw, ih, rem_w, rem_h, dx, dy;
    if (!wp)
        return 0;
    rp = (const UBYTE *)rd32(wp, WIN_RPORT);
    fp = rp ? (const UBYTE *)rd32(rp, 52) : (const UBYTE *)rd32(wp, WIN_IFONT);
    fw = (fp && rd16(fp, 24) > 0) ? (int)rd16(fp, 24) : 8;
    fh = (fp && rd16(fp, 20) > 0) ? (int)rd16(fp, 20) : 8;

    w = (int)rd16(wp, WIN_WIDTH);
    h = (int)rd16(wp, WIN_HEIGHT);
    bw = (int)wp[WIN_BORDERLEFT] + (int)wp[WIN_BORDERRIGHT];
    bh = (int)wp[WIN_BORDERTOP] + (int)wp[WIN_BORDERBOTTOM];
    min_w = bw + 40 * fw;
    min_h = bh + 12 * fh;
    wr16(wp, WIN_MINWIDTH, (UWORD)min_w);
    wr16(wp, WIN_MINHEIGHT, (UWORD)min_h);

    iw = w - bw;
    ih = h - bh;
    rem_w = (iw > 0) ? (iw % fw) : 0;
    rem_h = (ih > 0) ? (ih % fh) : 0;
    if ((rem_w == 0 && rem_h == 0) || (w == g_last_snap_w && h == g_last_snap_h)) {
        g_last_snap_w = 0;
        g_last_snap_h = 0;
        return 0;
    }
    dx = -rem_w;
    dy = -rem_h;
    if (w + dx < min_w)
        dx = fw - rem_w;
    if (h + dy < min_h)
        dy = fh - rem_h;
    g_last_snap_w = w;
    g_last_snap_h = h;
    ami_sizewindow(g_intbase, g_win, (long)dx, (long)dy);
    return 1;
}

static void term_update_geometry(int clear_grid) {
    const UBYTE *wp = (const UBYTE *)g_win;
    const UBYTE *fp;
    int w, h, bl, bt, br, bb, cols, rows;
    if (!wp)
        return;
    g_rp = (APTR)rd32(wp, WIN_RPORT);
    fp = g_rp ? (const UBYTE *)rd32((const UBYTE *)g_rp, 52) : (const UBYTE *)rd32(wp, WIN_IFONT);
    g_font_w = (fp && rd16(fp, 24) > 0) ? (int)rd16(fp, 24) : 8;
    g_font_h = (fp && rd16(fp, 20) > 0) ? (int)rd16(fp, 20) : 8;
    g_font_base = (fp && rd16(fp, 26) > 0) ? (int)rd16(fp, 26) : (g_font_h - 2);

    w = (int)rd16(wp, WIN_WIDTH);
    h = (int)rd16(wp, WIN_HEIGHT);
    bl = (int)(UBYTE)wp[WIN_BORDERLEFT];
    bt = (int)(UBYTE)wp[WIN_BORDERTOP];
    br = (int)(UBYTE)wp[WIN_BORDERRIGHT];
    bb = (int)(UBYTE)wp[WIN_BORDERBOTTOM];

    g_origin_x = bl;
    g_origin_y = bt;
    g_inner_w = w - bl - br;
    g_inner_h = h - bt - bb;
    cols = (g_inner_w > 0) ? (g_inner_w / g_font_w) : 1;
    rows = (g_inner_h > 0) ? (g_inner_h / g_font_h) : 1;
    if (cols < 1) cols = 1;
    if (cols > MAX_COLS) cols = MAX_COLS;
    if (rows < 1) rows = 1;
    if (rows > MAX_ROWS) rows = MAX_ROWS;
    g_cols = cols;
    g_rows = rows;
    if (g_cx >= g_cols) g_cx = g_cols - 1;
    if (g_cy >= g_rows) g_cy = g_rows - 1;

    g_rp_apen = -1;
    g_rp_bpen = -1;
    g_rp_drmd = -1;
    g_cur_drawn = 0;

    if (clear_grid) {
        term_clear_all(g_eff_attr);
    } else {
        term_repaint_all();
    }
    draw_status_bar();
}

/* --- OSC 777 native Intuition menu builder --- */

static void set_ptr_pair(UWORD *hi, UWORD *lo, const void *p) {
    ULONG v = (ULONG)p;
    *hi = (UWORD)(v >> 16);
    *lo = (UWORD)(v & 0xFFFFU);
}

static void detach_menustrip(void) {
    if (g_win && g_menu_attached) {
        ami_clearmenustrip(g_intbase, g_win);
        g_menu_attached = 0;
    }
    if (g_win) {
        ULONG flg = rd32((const UBYTE *)g_win, WIN_FLAGS);
        wr32((UBYTE *)g_win, WIN_FLAGS, flg | WFLG_RMBTRAP);
    }
}

static void clear_menus(void) {
    detach_menustrip();
    g_num_menus = 0;
    g_num_items = 0;
    if (g_win)
        trace_log("menustrip", 0L, (long)rd32((const UBYTE *)g_win, WIN_MENUSTRIP));
}

static void rebuild_menustrip(void) {
    const UBYTE *wp = (const UBYTE *)g_win;
    int item_h;
    UBYTE fg_pen, bg_pen;
    int mi, x = 8;
    if (!g_win || g_num_menus == 0)
        return;

    item_h = g_font_h + 3;
    bg_pen = wp[WIN_DETAILPEN];
    fg_pen = wp[WIN_BLOCKPEN];
    if (fg_pen == bg_pen) {
        bg_pen = 0;
        fg_pen = 1;
    }

    for (mi = 0; mi < g_num_menus; mi++) {
        HostMenu *hm = &g_menus[mi];
        struct Menu *next_m = (mi + 1 < g_num_menus) ? &g_menus[mi + 1].m : NULL;
        HostMenuItem *first = NULL;
        HostMenuItem *prev = NULL;
        int idx, y = 0, max_w = 96;
        int w = (int)strlen(hm->title) * g_font_w + 16;

        for (idx = 0; idx < g_num_items; idx++) {
            if (g_items[idx].menu_idx == mi) {
                int iw = (int)strlen(g_items[idx].label) * g_font_w + 16;
                if (g_items[idx].comm_key)
                    iw += g_font_w * 3 + 12;
                if (iw > max_w)
                    max_w = iw;
            }
        }

        for (idx = 0; idx < g_num_items; idx++) {
            HostMenuItem *it = &g_items[idx];
            if (it->menu_idx != mi)
                continue;
            memset(&it->it, 0, sizeof(it->it));
            it->it.FrontPen = fg_pen;
            it->it.BackPen = bg_pen;
            it->it.DrawMode = JAM2;
            it->it.LeftEdge = 4;
            it->it.TopEdge = 1;
            it->it.IText = (UBYTE *)it->label;
            it->it.NextText = NULL;

            memset(&it->mi, 0, sizeof(it->mi));
            it->mi.LeftEdge = 0;
            it->mi.TopEdge = (WORD)y;
            it->mi.Width = (WORD)max_w;
            it->mi.Height = (WORD)item_h;
            it->mi.Flags = ITEMTEXT | ITEMENABLED | HIGHCOMP;
            if (it->comm_key) {
                it->mi.Flags |= COMMSEQ;
                it->mi.Command = (BYTE)it->comm_key;
            }
            set_ptr_pair(&it->mi.ItemFill_hi, &it->mi.ItemFill_lo, &it->it);
            it->mi.NextSelect = MENUNULL;
            if (!first)
                first = it;
            if (prev)
                set_ptr_pair(&prev->mi.NextItem_hi, &prev->mi.NextItem_lo, &it->mi);
            prev = it;
            y += item_h;
        }

        memset(&hm->m, 0, sizeof(hm->m));
        set_ptr_pair(&hm->m.NextMenu_hi, &hm->m.NextMenu_lo, next_m);
        hm->m.LeftEdge = (WORD)x;
        hm->m.TopEdge = 0;
        hm->m.Width = (WORD)w;
        hm->m.Height = (WORD)(g_font_h + 2);
        hm->m.Flags = MENUENABLED;
        set_ptr_pair(&hm->m.MenuName_hi, &hm->m.MenuName_lo, hm->title);
        set_ptr_pair(&hm->m.FirstItem_hi, &hm->m.FirstItem_lo, first ? &first->mi : NULL);
        x += w + 8;
    }

    {
        ULONG flg = rd32(wp, WIN_FLAGS);
        wr32((UBYTE *)g_win, WIN_FLAGS, flg & ~WFLG_RMBTRAP);
    }
    if (ami_setmenustrip(g_intbase, g_win, &g_menus[0].m))
        g_menu_attached = 1;
    trace_log("menustrip", (long)g_num_menus, (long)rd32(wp, WIN_MENUSTRIP));
}

static void set_window_title(const char *s, int len) {
    size_t n;
    if (len <= 0) {
        strcpy(g_win_title, "Dolce");
    } else {
        n = (size_t)len;
        if (n >= sizeof(g_win_title))
            n = sizeof(g_win_title) - 1;
        memcpy(g_win_title, s, n);
        g_win_title[n] = '\0';
    }
    if (g_win)
        ami_setwintitle(g_intbase, g_win, g_win_title);
}

static void set_child_title(const char *cmd) {
    char buf[128];
    const char *p = cmd;
    const char *tok_end;
    const char *base;
    size_t blen;
    while (*p == ' ' || *p == '\t')
        p++;
    tok_end = p;
    while (*tok_end && *tok_end != ' ' && *tok_end != '\t')
        tok_end++;
    base = tok_end;
    while (base > p && base[-1] != '/' && base[-1] != ':')
        base--;
    blen = (size_t)(tok_end - base);
    if (blen == 0) {
        set_window_title("", 0);
        return;
    }
    if (blen > sizeof(buf) - 10)
        blen = sizeof(buf) - 10;
    memcpy(buf, "Dolce -- ", 9);
    memcpy(buf + 9, base, blen);
    buf[9 + blen] = '\0';
    set_window_title(buf, (int)(9 + blen));
}

static void draw_status_bar(void) {
    int x0, y0, x1, y1, avail_w, max_chars, slen, ty;
    const char *sep;
    int lx_end, rx_start;
    if (!g_rp || !g_status_text[0] || g_rows < 2 || g_inner_w <= 0 || g_inner_h <= 0 || g_font_w <= 0)
        return;
    x0 = g_origin_x;
    x1 = g_origin_x + g_inner_w - 1;
    y0 = g_origin_y + (g_rows - 1) * g_font_h;
    y1 = g_origin_y + g_inner_h - 1;
    if (x1 < x0 + 8 || y1 < y0)
        return;
    avail_w = x1 - x0 - 4;
    max_chars = avail_w / g_font_w;
    if (max_chars <= 0)
        return;
    rp_set_drmd(JAM2);
    rp_set_apen(1);
    rp_set_bpen(2);
    ty = y0 + g_font_base;
    if (ty > y1)
        ty = y1;
    sep = strchr(g_status_text, '\t');
    lx_end = x0 + 2;
    rx_start = x1 - 1;
    if (sep) {
        int rlen = (int)strlen(sep + 1);
        int llen = (int)(sep - g_status_text);
        if (rlen > max_chars)
            rlen = max_chars;
        if (llen > max_chars - rlen - 1)
            llen = max_chars - rlen - 1;
        if (llen > 0) {
            ami_gfx_move(g_gfxbase, g_rp, x0 + 2, ty);
            ami_gfx_text(g_gfxbase, g_rp, g_status_text, llen);
            lx_end = x0 + 2 + llen * g_font_w;
        }
        if (rlen > 0) {
            rx_start = x1 - 2 - rlen * g_font_w;
            ami_gfx_move(g_gfxbase, g_rp, rx_start, ty);
            ami_gfx_text(g_gfxbase, g_rp, sep + 1, rlen);
        }
    } else {
        slen = (int)strlen(g_status_text);
        if (slen > max_chars)
            slen = max_chars;
        if (slen > 0) {
            ami_gfx_move(g_gfxbase, g_rp, x0 + 2, ty);
            ami_gfx_text(g_gfxbase, g_rp, g_status_text, slen);
            lx_end = x0 + 2 + slen * g_font_w;
        }
    }
    rp_set_apen(2);
    ami_gfx_rectfill(g_gfxbase, g_rp, x0, y0, x0 + 1, y1);
    if (lx_end < rx_start)
        ami_gfx_rectfill(g_gfxbase, g_rp, lx_end, y0, rx_start - 1, y1);
    ami_gfx_rectfill(g_gfxbase, g_rp, x1 - 1, y0, x1, y1);
}

static void handle_osc_777(const char *s, int len);

static void install_break_menu(void) {
    clear_menus();
    handle_osc_777("M|Program|^C:Break", 18);
}

static void set_scroll_gadgets_visible(int show) {
    if (!g_win || !g_intbase || !g_scroll_init)
        return;
    if (show) {
        if (!g_scroll_attached) {
            wr32(g_gad_up, GAD_NEXT, 0UL);
            wr32(g_gad_down, GAD_NEXT, 0UL);
            if (!g_modal) {
                wr16(g_gad_up, GAD_FLAGS, rd16(g_gad_up, GAD_FLAGS) & (UWORD)~GFLG_DISABLED);
                wr16(g_gad_down, GAD_FLAGS, rd16(g_gad_down, GAD_FLAGS) & (UWORD)~GFLG_DISABLED);
            }
            ami_addgadget(g_intbase, g_win, g_gad_up, 0xFFFFL);
            ami_addgadget(g_intbase, g_win, g_gad_down, 0xFFFFL);
            g_scroll_attached = 1;
        }
        ami_refreshwinframe(g_intbase, g_win);
        ami_refreshgadgets(g_intbase, g_gad_up, g_win, NULL);
    } else if (g_scroll_attached) {
        ami_removegadget(g_intbase, g_win, g_gad_up);
        ami_removegadget(g_intbase, g_win, g_gad_down);
        wr32(g_gad_up, GAD_NEXT, 0UL);
        wr32(g_gad_down, GAD_NEXT, 0UL);
        g_scroll_attached = 0;
        g_active_gad = 0;
        ami_refreshwinframe(g_intbase, g_win);
    }
}

static void set_modal_mode(int on) {
    if (g_modal == on)
        return;
    g_modal = on;
    if (g_win) {
        ULONG flg = rd32((const UBYTE *)g_win, WIN_FLAGS);
        if (on)
            wr32((UBYTE *)g_win, WIN_FLAGS, flg | WFLG_RMBTRAP);
        else if (g_menu_attached)
            wr32((UBYTE *)g_win, WIN_FLAGS, flg & ~WFLG_RMBTRAP);
    }
    if (g_scroll_init && rd16(g_gad_up, GAD_ID) == GAD_ID_UP) {
        UWORD fup = rd16(g_gad_up, GAD_FLAGS);
        UWORD fdn = rd16(g_gad_down, GAD_FLAGS);
        if (on) {
            wr16(g_gad_up, GAD_FLAGS, fup | GFLG_DISABLED);
            wr16(g_gad_down, GAD_FLAGS, fdn | GFLG_DISABLED);
            if (g_win && g_intbase && g_scroll_attached)
                ami_refreshgadgets(g_intbase, g_gad_up, g_win, NULL);
        } else {
            wr16(g_gad_up, GAD_FLAGS, fup & (UWORD)~GFLG_DISABLED);
            wr16(g_gad_down, GAD_FLAGS, fdn & (UWORD)~GFLG_DISABLED);
            if (g_win && g_intbase && g_scroll_attached) {
                ami_refreshwinframe(g_intbase, g_win);
                ami_refreshgadgets(g_intbase, g_gad_up, g_win, NULL);
            }
        }
    }
    if (on)
        g_active_gad = 0;
}

static void handle_osc_777(const char *s, int len) {
    if (len >= 1 && s[0] == 'C') {
        set_modal_mode(0);
        clear_menus();
        g_status_text[0] = '\0';
        return;
    }
    if (len >= 2 && s[0] == 'L') {
        set_modal_mode(s[1] == '1');
        return;
    }
    if (len >= 1 && s[0] == 'S') {
        int slen = len - 1;
        if (slen >= (int)sizeof(g_status_text))
            slen = (int)sizeof(g_status_text) - 1;
        if (slen > 0)
            memcpy(g_status_text, s + 1, (size_t)slen);
        g_status_text[slen] = '\0';
        draw_status_bar();
        return;
    }
    if (len >= 4 && s[0] == 'M' && s[1] == '|') {
        const char *end = s + len;
        const char *p1 = (const char *)memchr(s + 2, '|', (size_t)(len - 2));
        const char *cur;
        size_t tlen, clen;
        int m_idx, max_w = 0;

        if (!p1)
            return;
        tlen = (size_t)(p1 - (s + 2));
        if (tlen == 0 || g_num_menus >= MAX_MENUS)
            return;

        cur = p1 + 1;
        while (cur < end) {
            const char *nb = (const char *)memchr(cur, '|', (size_t)(end - cur));
            const char *se = nb ? nb : end;
            size_t slen = (size_t)(se - cur);
            if (slen >= 4 && cur[2] == ':') {
                int llen = (int)(slen - 3);
                int need = (cur[0] == '^') ? (llen + 5) : (llen + 4);
                if (need > max_w)
                    max_w = need;
            }
            if (!nb)
                break;
            cur = nb + 1;
        }

        detach_menustrip();
        m_idx = g_num_menus++;
        clen = tlen;
        if (clen >= sizeof(g_menus[m_idx].title))
            clen = sizeof(g_menus[m_idx].title) - 1;
        memcpy(g_menus[m_idx].title, s + 2, clen);
        g_menus[m_idx].title[clen] = '\0';
        g_menus[m_idx].item_count = 0;

        cur = p1 + 1;
        while (cur < end && g_num_items < MAX_ITEMS) {
            const char *nb = (const char *)memchr(cur, '|', (size_t)(end - cur));
            const char *se = nb ? nb : end;
            size_t slen = (size_t)(se - cur);
            if (slen >= 4 && cur[2] == ':') {
                char mod = cur[0];
                char key = cur[1];
                size_t llen = slen - 3;
                HostMenuItem *it = &g_items[g_num_items++];
                g_menus[m_idx].item_count++;
                it->menu_idx = m_idx;
                it->comm_key = '\0';
                if (llen >= sizeof(it->label))
                    llen = sizeof(it->label) - 1;
                memcpy(it->label, cur + 3, llen);
                if (mod == '^') {
                    int pad = max_w - (int)llen - 4;
                    if (pad < 1)
                        pad = 1;
                    if (llen + (size_t)pad + 4 < sizeof(it->label)) {
                        memset(it->label + llen, ' ', (size_t)pad);
                        it->label[llen + (size_t)pad]     = '(';
                        it->label[llen + (size_t)pad + 1] = '^';
                        it->label[llen + (size_t)pad + 2] = key;
                        it->label[llen + (size_t)pad + 3] = ')';
                        it->label[llen + (size_t)pad + 4] = '\0';
                    } else {
                        it->label[llen] = '\0';
                    }
                    it->shortcut[0] = (char)(key & 0x1F);
                    it->shortcut_len = 1;
                } else {
                    it->label[llen] = '\0';
                    it->shortcut[0] = 0x1B;
                    it->shortcut[1] = mod;
                    it->shortcut[2] = key;
                    it->shortcut_len = 3;
                }
            }
            if (!nb)
                break;
            cur = nb + 1;
        }
        rebuild_menustrip();
    }
}

static void handle_osc(const char *s, int len) {
    if (len >= 4 && strncmp(s, "777;", 4) == 0) {
        handle_osc_777(s + 4, len - 4);
    } else if (len >= 2 && (s[0] == '0' || s[0] == '2') && s[1] == ';') {
        set_window_title(s + 2, len - 2);
    }
}

/* --- Unified ANSI / CSI / OSC 777 output stream parser --- */

static void emit_dsr_reply(void) {
    char rep[24];
    int r = g_cy + 1;
    int c = g_cx + 1;
    int n = 0;
    rep[n++] = (char)0x9B;
    if (r >= 100) rep[n++] = (char)('0' + (r / 100) % 10);
    if (r >= 10)  rep[n++] = (char)('0' + (r / 10) % 10);
    rep[n++] = (char)('0' + (r % 10));
    rep[n++] = ';';
    if (c >= 100) rep[n++] = (char)('0' + (c / 100) % 10);
    if (c >= 10)  rep[n++] = (char)('0' + (c / 10) % 10);
    rep[n++] = (char)('0' + (c % 10));
    rep[n++] = 'R';
    in_push_str(rep, n);
}

static void csi_reset(void) {
    int i;
    for (i = 0; i < CSI_MAX_PARAMS; i++)
        g_csi_params[i] = 0;
    g_csi_nparam = 0;
    g_csi_cur = 0;
    g_csi_have_dig = 0;
    g_csi_priv = 0;
}

static void handle_csi_final(UBYTE cmd) {
    int p0, p1, i;
    UBYTE attr;
    if (g_csi_have_dig && g_csi_nparam < CSI_MAX_PARAMS)
        g_csi_params[g_csi_nparam++] = g_csi_cur;
    p0 = (g_csi_nparam >= 1) ? g_csi_params[0] : 0;
    p1 = (g_csi_nparam >= 2) ? g_csi_params[1] : 0;

    switch (cmd) {
    case 'H':
    case 'f':
        g_cy = (p0 > 0) ? (p0 - 1) : 0;
        g_cx = (p1 > 0) ? (p1 - 1) : 0;
        if (g_cy < 0) g_cy = 0;
        if (g_cy >= g_rows) g_cy = g_rows - 1;
        if (g_cx < 0) g_cx = 0;
        if (g_cx >= g_cols) g_cx = g_cols - 1;
        g_wrap_pending = 0;
        break;
    case 'A':
        g_cy -= (p0 > 0) ? p0 : 1;
        if (g_cy < 0) g_cy = 0;
        g_wrap_pending = 0;
        break;
    case 'B':
        g_cy += (p0 > 0) ? p0 : 1;
        if (g_cy >= g_rows) g_cy = g_rows - 1;
        g_wrap_pending = 0;
        break;
    case 'C':
        g_cx += (p0 > 0) ? p0 : 1;
        if (g_cx >= g_cols) g_cx = g_cols - 1;
        g_wrap_pending = 0;
        break;
    case 'D':
        g_cx -= (p0 > 0) ? p0 : 1;
        if (g_cx < 0) g_cx = 0;
        g_wrap_pending = 0;
        break;
    case 'J':
        attr = g_eff_attr;
        g_wrap_pending = 0;
        if (p0 == 2) {
            term_clear_all(attr);
        } else if (p0 == 1) {
            for (i = 0; i < g_cy; i++)
                clear_row_range_gfx(i, 0, g_cols - 1, attr);
            clear_row_range_gfx(g_cy, 0, g_cx, attr);
        } else {
            clear_row_range_gfx(g_cy, g_cx, g_cols - 1, attr);
            for (i = g_cy + 1; i < g_rows; i++)
                clear_row_range_gfx(i, 0, g_cols - 1, attr);
        }
        break;
    case 'K':
        attr = g_eff_attr;
        g_wrap_pending = 0;
        if (p0 == 2) {
            clear_row_range_gfx(g_cy, 0, g_cols - 1, attr);
        } else if (p0 == 1) {
            clear_row_range_gfx(g_cy, 0, g_cx, attr);
        } else {
            clear_row_range_gfx(g_cy, g_cx, g_cols - 1, attr);
        }
        break;
    case 'm':
        if (g_csi_nparam == 0) {
            g_fg_pen = 1;
            g_bg_pen = 0;
            g_rev_vid = 0;
        }
        for (i = 0; i < g_csi_nparam; i++) {
            int v = g_csi_params[i];
            if (v == 0) {
                g_fg_pen = 1;
                g_bg_pen = 0;
                g_rev_vid = 0;
            } else if (v == 7) {
                g_rev_vid = 1;
            } else if (v == 27) {
                g_rev_vid = 0;
            } else if (v >= 30 && v <= 37) {
                g_fg_pen = (UBYTE)(v - 30);
            } else if (v == 39) {
                g_fg_pen = 1;
            } else if (v >= 40 && v <= 47) {
                g_bg_pen = (UBYTE)(v - 40);
            } else if (v == 49) {
                g_bg_pen = 0;
            }
        }
        update_eff_attr();
        break;
    case 'p':
        if (g_csi_have_dig && p0 == 0)
            g_cur_vis = 0;
        else
            g_cur_vis = 1;
        break;
    case 'S':
        term_scroll_lines(p0 > 0 ? p0 : 1);
        break;
    case 'T':
        term_scroll_lines(-(p0 > 0 ? p0 : 1));
        break;
    case 'h':
        if (g_csi_priv == '?' && p0 == 25)
            g_cur_vis = 1;
        break;
    case 'l':
        if (g_csi_priv == '?' && p0 == 25)
            g_cur_vis = 0;
        break;
    case 'n':
        if (p0 == 6)
            emit_dsr_reply();
        break;
    default:
        break;
    }
}

static void term_put_bytes(const char *buf, long len) {
    long i;
    if (len <= 0)
        return;
    if (g_auto_len > 0) {
        FILE *cf = fopen("DH0:dolce_con.log", "ab");
        if (cf) {
            fwrite(buf, 1, (size_t)len, cf);
            fclose(cf);
        }
    }

    for (i = 0; i < len; i++) {
        UBYTE c = (UBYTE)buf[i];

        if (g_term_state == ST_NORM) {
            if (c >= 32 && c != 127 && c != 0x9B) {
                long run_start = i;
                int max_run, run_len;
                if (g_wrap_pending) {
                    g_cx = 0;
                    term_linefeed();
                    g_wrap_pending = 0;
                }
                max_run = g_cols - g_cx;
                run_len = 1;
                while (run_len < max_run && i + 1 < len) {
                    UBYTE nc = (UBYTE)buf[i + 1];
                    if (nc < 32 || nc == 127 || nc == 0x9B)
                        break;
                    i++;
                    run_len++;
                }
                term_put_span(g_cy, g_cx, buf + run_start, run_len);
                if (g_cx + run_len < g_cols) {
                    g_cx += run_len;
                } else {
                    g_cx = g_cols - 1;
                    g_wrap_pending = 1;
                }
                continue;
            }

            if (c == 0x1B) {
                g_term_state = ST_ESC;
            } else if (c == 0x9B) {
                csi_reset();
                g_term_state = ST_CSI;
            } else if (c == '\r') {
                g_cx = 0;
                g_wrap_pending = 0;
            } else if (c == '\n') {
                g_cx = 0;
                g_wrap_pending = 0;
                term_linefeed();
            } else if (c == '\b') {
                if (g_wrap_pending)
                    g_wrap_pending = 0;
                else if (g_cx > 0)
                    g_cx--;
            } else if (c == '\f') {
                g_cx = 0;
                g_cy = 0;
                g_wrap_pending = 0;
                term_clear_all(g_eff_attr);
            } else if (c == '\t') {
                int target = (g_cx + 8) & ~7;
                char sp = ' ';
                if (target > g_cols) target = g_cols;
                while (g_cx < target && !g_wrap_pending)
                    term_put_bytes(&sp, 1);
                cursor_undraw();
            }
        } else if (g_term_state == ST_ESC) {
            if (c == '[') {
                csi_reset();
                g_term_state = ST_CSI;
            } else if (c == ']') {
                g_osc_len = 0;
                g_term_state = ST_OSC;
            } else if (c == 'c') {
                g_fg_pen = 1;
                g_bg_pen = 0;
                g_rev_vid = 0;
                update_eff_attr();
                g_cur_vis = 1;
                g_cx = 0;
                g_cy = 0;
                g_wrap_pending = 0;
                term_clear_all(g_eff_attr);
                g_term_state = ST_NORM;
            } else {
                g_term_state = ST_NORM;
            }
        } else if (g_term_state == ST_CSI) {
            if (c >= '0' && c <= '9') {
                g_csi_cur = g_csi_cur * 10 + (int)(c - '0');
                g_csi_have_dig = 1;
            } else if (c == ';') {
                if (g_csi_nparam < CSI_MAX_PARAMS)
                    g_csi_params[g_csi_nparam++] = g_csi_cur;
                g_csi_cur = 0;
                g_csi_have_dig = 0;
            } else if (c == '?') {
                g_csi_priv = '?';
            } else if (c >= 0x20 && c <= 0x2F) {
                /* Intermediate bytes such as space in `CSI 0  p` */
            } else if (c >= 0x40 && c <= 0x7E) {
                handle_csi_final(c);
                g_term_state = ST_NORM;
            } else if (c == 0x1B) {
                g_term_state = ST_ESC;
            }
        } else if (g_term_state == ST_OSC) {
            if (c == 0x07) {
                handle_osc(g_osc_buf, g_osc_len);
                g_term_state = ST_NORM;
            } else if (c == 0x1B) {
                g_term_state = ST_OSC_ESC;
            } else if (g_osc_len < OSC_BUF_SIZE) {
                g_osc_buf[g_osc_len++] = (char)c;
            }
        } else {
            if (c == '\\')
                handle_osc(g_osc_buf, g_osc_len);
            g_term_state = ST_NORM;
        }
    }

    if (g_cur_drawn && (!g_cur_vis || g_cur_dx != g_cx || g_cur_dy != g_cy))
        cursor_undraw();
    cursor_draw();
}

/* --- DosPacket & IDCMP dispatch --- */

static void reply_packet(struct DosPacket *pkt, long res1, long res2) {
    struct MsgPort *reply_port = pkt->dp_Port;
    struct Message *msg = pkt->dp_Link;
    ULONG pkt_addr = (ULONG)pkt;
    pkt->dp_Res1 = res1;
    pkt->dp_Res2 = res2;
    pkt->dp_Port = g_pkt_port;
    msg->ln_Name_hi = (UWORD)(pkt_addr >> 16);
    msg->ln_Name_lo = (UWORD)(pkt_addr & 0xFFFFU);
    ami_putmsg(reply_port, msg);
}

static void set_reply_port(struct Message *msg, struct MsgPort *port) {
    ULONG p = (ULONG)port;
    msg->mn_ReplyPort_hi = (UWORD)(p >> 16);
    msg->mn_ReplyPort_lo = (UWORD)(p & 0xFFFFU);
}

static struct DosPacket *msg_to_pkt(const struct Message *msg) {
    ULONG a = ((ULONG)msg->ln_Name_hi << 16) | (ULONG)msg->ln_Name_lo;
    return (struct DosPacket *)a;
}

static HostMenuItem *find_menu_item(int m_idx, int ord) {
    int i, seen = 0;
    if (m_idx < 0 || m_idx >= g_num_menus || ord < 0)
        return NULL;
    for (i = 0; i < g_num_items; i++) {
        if (g_items[i].menu_idx == m_idx) {
            if (seen == ord)
                return &g_items[i];
            seen++;
        }
    }
    return NULL;
}

static void attach_scroll_gadgets(void) {
    const UBYTE *wp = (const UBYTE *)g_win;
    const UBYTE *g;
    int win_w, win_h, br;
    int sz_left, sz_top, sz_w, sz_h;
    int gad_left, gad_w, btn_h, dn_top, up_top;
    int n_rows, y0, mid_l, mid_r, r;

    if (!wp)
        return;
    win_w = (int)rd16(wp, WIN_WIDTH);
    win_h = (int)rd16(wp, WIN_HEIGHT);
    br = (int)(UBYTE)wp[WIN_BORDERRIGHT];
    if (br < 10)
        br = 18;

    /* Default fallback matching standard right-border sizing gadget */
    sz_w = br;
    sz_h = 11;
    sz_left = -(br - 1);
    sz_top = -10;

    g = (const UBYTE *)rd32(wp, WIN_FIRSTGADGET);
    while (g) {
        UWORD gtype = rd16(g, GAD_TYPE);
        if ((gtype & GTYP_SYSTYPEMASK) == GTYP_SIZING) {
            UWORD gflg = rd16(g, GAD_FLAGS);
            int gl = (int)(WORD)rd16(g, GAD_LEFT);
            int gt = (int)(WORD)rd16(g, GAD_TOP);
            int gw = (int)(WORD)rd16(g, GAD_WIDTH);
            int gh = (int)(WORD)rd16(g, GAD_HEIGHT);
            if (!(gflg & GFLG_RELRIGHT))
                gl = gl - win_w + 1;
            if (!(gflg & GFLG_RELBOTTOM))
                gt = gt - win_h + 1;
            if (gw >= 10) {
                sz_left = gl;
                sz_top = gt;
                sz_w = gw;
                if (gh >= 8)
                    sz_h = gh;
            }
            break;
        }
        g = (const UBYTE *)rd32(g, GAD_NEXT);
    }

    gad_left = sz_left;
    gad_w = (sz_w >= 10) ? sz_w : 10;
    btn_h = (sz_h >= 11 && sz_h <= 16) ? sz_h : SCROLL_BTN_H;
    dn_top = sz_top - btn_h;
    up_top = dn_top - btn_h;

    /* 3D bevel polylines for gad_w x btn_h box */
    g_bev_tl_xy[0] = 0;                  g_bev_tl_xy[1] = (WORD)(btn_h - 1);
    g_bev_tl_xy[2] = 0;                  g_bev_tl_xy[3] = 0;
    g_bev_tl_xy[4] = (WORD)(gad_w - 1);  g_bev_tl_xy[5] = 0;

    g_bev_br_xy[0] = 1;                  g_bev_br_xy[1] = (WORD)(btn_h - 1);
    g_bev_br_xy[2] = (WORD)(gad_w - 1);  g_bev_br_xy[3] = (WORD)(btn_h - 1);
    g_bev_br_xy[4] = (WORD)(gad_w - 1);  g_bev_br_xy[5] = 1;

    /* Solid centered Up and Down arrow triangles via 45-degree zig-zag polylines */
    n_rows = (gad_w >= 16) ? 5 : 4;
    y0 = (btn_h - n_rows) / 2;
    mid_l = (gad_w - 2) / 2;
    mid_r = mid_l + 1;
    for (r = 0; r < n_rows; r++) {
        int y = y0 + r;
        int ux0 = mid_l - r;
        int ux1 = mid_r + r;
        int k = (n_rows - 1) - r;
        int dx0 = mid_l - k;
        int dx1 = mid_r + k;
        if ((r & 1) == 0) {
            g_arr_up_xy[r * 4 + 0] = (WORD)ux0; g_arr_up_xy[r * 4 + 1] = (WORD)y;
            g_arr_up_xy[r * 4 + 2] = (WORD)ux1; g_arr_up_xy[r * 4 + 3] = (WORD)y;
            g_arr_dn_xy[r * 4 + 0] = (WORD)dx0; g_arr_dn_xy[r * 4 + 1] = (WORD)y;
            g_arr_dn_xy[r * 4 + 2] = (WORD)dx1; g_arr_dn_xy[r * 4 + 3] = (WORD)y;
        } else {
            g_arr_up_xy[r * 4 + 0] = (WORD)ux1; g_arr_up_xy[r * 4 + 1] = (WORD)y;
            g_arr_up_xy[r * 4 + 2] = (WORD)ux0; g_arr_up_xy[r * 4 + 3] = (WORD)y;
            g_arr_dn_xy[r * 4 + 0] = (WORD)dx1; g_arr_dn_xy[r * 4 + 1] = (WORD)y;
            g_arr_dn_xy[r * 4 + 2] = (WORD)dx0; g_arr_dn_xy[r * 4 + 3] = (WORD)y;
        }
    }

    memset(g_up_norm, 0, sizeof(g_up_norm));
    g_up_norm[0].FrontPen = 2; g_up_norm[0].DrawMode = JAM1; g_up_norm[0].Count = 3;
    g_up_norm[0].XY = g_bev_tl_xy; g_up_norm[0].NextBorder = &g_up_norm[1];
    g_up_norm[1].FrontPen = 1; g_up_norm[1].DrawMode = JAM1; g_up_norm[1].Count = 3;
    g_up_norm[1].XY = g_bev_br_xy; g_up_norm[1].NextBorder = &g_up_norm[2];
    g_up_norm[2].FrontPen = 1; g_up_norm[2].DrawMode = JAM1; g_up_norm[2].Count = (BYTE)(n_rows * 2);
    g_up_norm[2].XY = g_arr_up_xy; g_up_norm[2].NextBorder = NULL;

    memset(g_up_sel, 0, sizeof(g_up_sel));
    g_up_sel[0].FrontPen = 1; g_up_sel[0].DrawMode = JAM1; g_up_sel[0].Count = 3;
    g_up_sel[0].XY = g_bev_tl_xy; g_up_sel[0].NextBorder = &g_up_sel[1];
    g_up_sel[1].FrontPen = 2; g_up_sel[1].DrawMode = JAM1; g_up_sel[1].Count = 3;
    g_up_sel[1].XY = g_bev_br_xy; g_up_sel[1].NextBorder = &g_up_sel[2];
    g_up_sel[2].FrontPen = 2; g_up_sel[2].DrawMode = JAM1; g_up_sel[2].Count = (BYTE)(n_rows * 2);
    g_up_sel[2].XY = g_arr_up_xy; g_up_sel[2].NextBorder = NULL;

    memset(g_dn_norm, 0, sizeof(g_dn_norm));
    g_dn_norm[0].FrontPen = 2; g_dn_norm[0].DrawMode = JAM1; g_dn_norm[0].Count = 3;
    g_dn_norm[0].XY = g_bev_tl_xy; g_dn_norm[0].NextBorder = &g_dn_norm[1];
    g_dn_norm[1].FrontPen = 1; g_dn_norm[1].DrawMode = JAM1; g_dn_norm[1].Count = 3;
    g_dn_norm[1].XY = g_bev_br_xy; g_dn_norm[1].NextBorder = &g_dn_norm[2];
    g_dn_norm[2].FrontPen = 1; g_dn_norm[2].DrawMode = JAM1; g_dn_norm[2].Count = (BYTE)(n_rows * 2);
    g_dn_norm[2].XY = g_arr_dn_xy; g_dn_norm[2].NextBorder = NULL;

    memset(g_dn_sel, 0, sizeof(g_dn_sel));
    g_dn_sel[0].FrontPen = 1; g_dn_sel[0].DrawMode = JAM1; g_dn_sel[0].Count = 3;
    g_dn_sel[0].XY = g_bev_tl_xy; g_dn_sel[0].NextBorder = &g_dn_sel[1];
    g_dn_sel[1].FrontPen = 2; g_dn_sel[1].DrawMode = JAM1; g_dn_sel[1].Count = 3;
    g_dn_sel[1].XY = g_bev_br_xy; g_dn_sel[1].NextBorder = &g_dn_sel[2];
    g_dn_sel[2].FrontPen = 2; g_dn_sel[2].DrawMode = JAM1; g_dn_sel[2].Count = (BYTE)(n_rows * 2);
    g_dn_sel[2].XY = g_arr_dn_xy; g_dn_sel[2].NextBorder = NULL;

    memset(g_gad_up, 0, sizeof(g_gad_up));
    wr16(g_gad_up, GAD_LEFT, (UWORD)(WORD)gad_left);
    wr16(g_gad_up, GAD_TOP, (UWORD)(WORD)up_top);
    wr16(g_gad_up, GAD_WIDTH, (UWORD)gad_w);
    wr16(g_gad_up, GAD_HEIGHT, (UWORD)btn_h);
    wr16(g_gad_up, GAD_FLAGS, GFLG_RELRIGHT | GFLG_RELBOTTOM | GFLG_GADGHIMAGE);
    wr16(g_gad_up, GAD_ACTIVATION, GACT_RELVERIFY | GACT_IMMEDIATE | GACT_RIGHTBORDER);
    wr16(g_gad_up, GAD_TYPE, GTYP_BOOLGADGET);
    wr32(g_gad_up, GAD_RENDER, (ULONG)&g_up_norm[0]);
    wr32(g_gad_up, GAD_SELECT, (ULONG)&g_up_sel[0]);
    wr16(g_gad_up, GAD_ID, GAD_ID_UP);

    memset(g_gad_down, 0, sizeof(g_gad_down));
    wr16(g_gad_down, GAD_LEFT, (UWORD)(WORD)gad_left);
    wr16(g_gad_down, GAD_TOP, (UWORD)(WORD)dn_top);
    wr16(g_gad_down, GAD_WIDTH, (UWORD)gad_w);
    wr16(g_gad_down, GAD_HEIGHT, (UWORD)btn_h);
    wr16(g_gad_down, GAD_FLAGS, GFLG_RELRIGHT | GFLG_RELBOTTOM | GFLG_GADGHIMAGE);
    wr16(g_gad_down, GAD_ACTIVATION, GACT_RELVERIFY | GACT_IMMEDIATE | GACT_RIGHTBORDER);
    wr16(g_gad_down, GAD_TYPE, GTYP_BOOLGADGET);
    wr32(g_gad_down, GAD_RENDER, (ULONG)&g_dn_norm[0]);
    wr32(g_gad_down, GAD_SELECT, (ULONG)&g_dn_sel[0]);
    wr16(g_gad_down, GAD_ID, GAD_ID_DOWN);

    g_scroll_init = 1;
    g_rp_apen = -1;
    g_rp_bpen = -1;
    g_rp_drmd = -1;
}

static void trigger_scroll_gadget(int gad_id) {
    /* Inject universal AmigaOS / VT CSI PageUp (0x9B 'T') / PageDown (0x9B 'S') */
    if (gad_id == GAD_ID_UP)
        in_push_str("\x9bT", 2);
    else if (gad_id == GAD_ID_DOWN)
        in_push_str("\x9bS", 2);
}

static void signal_child_break(void) {
    APTR sig_task = (g_sig_port && ((const UBYTE *)g_sig_port)[MP_FLAGS] == PA_SIGNAL)
                    ? (APTR)rd32((const UBYTE *)g_sig_port, MP_SIGTASK) : NULL;
    trace_log("sig_break", (long)sig_task, (long)g_child_proc);
    if (sig_task)
        ami_signal(sig_task, (long)SIGBREAKF_CTRL_C);
    if (g_child_proc)
        ami_signal(g_child_proc, (long)SIGBREAKF_CTRL_C);
}

static int trigger_break_if_child(void) {
    if (!g_launch_pending || g_ide_state == IDE_PANO)
        return 0;
    signal_child_break();
    if (!g_raw_mode) {
        g_line_len = 0;
        if (g_pending_read) {
            reply_packet(g_pending_read, 0, 0);
            g_pending_read = NULL;
        }
        return 1;
    }
    return 0;
}

static void handle_menupick(UWORD code) {
    int hops = 0;
    while (code != MENUNULL && hops < MAX_ITEMS) {
        int m = (int)MENUNUM(code);
        int ord = (int)ITEMNUM(code);
        HostMenuItem *hm = find_menu_item(m, ord);
        if (!hm)
            break;
        trace_log("menupick", (long)m, (long)ord);
        if (hm->shortcut_len == 1 && hm->shortcut[0] == 0x03 && trigger_break_if_child()) {
            code = hm->mi.NextSelect;
            hops++;
            continue;
        }
        in_push_str(hm->shortcut, hm->shortcut_len);
        code = hm->mi.NextSelect;
        hops++;
    }
}

static void handle_idcmp(struct IntuiMessage *im) {
    ULONG cls = im->Class;
    UWORD code = im->Code;
    UWORD qual = im->Qualifier;
    APTR iaddr = im->IAddress;
    ULONG dead = (cls == IDCMP_RAWKEY && iaddr) ? rd32((const UBYTE *)iaddr, 0) : 0UL;
    UWORD gad_id = ((cls == IDCMP_GADGETDOWN || cls == IDCMP_GADGETUP) && iaddr)
                   ? rd16((const UBYTE *)iaddr, GAD_ID) : 0U;

    if (cls == IDCMP_MENUPICK && code != MENUNULL && !g_modal)
        handle_menupick(code);

    ami_replymsg(&im->ExecMessage);

    if (cls == IDCMP_CLOSEWINDOW) {
        if (g_modal)
            return;
        g_active_gad = 0;
        if (g_launch_pending && g_ide_state == IDE_PANO) {
            in_push(0x18); /* Ctrl+X: let pano prompt on modified buffer */
        } else {
            g_closing = 1;
            in_push(0x03); /* Ctrl+C */
            in_push('\n');
            signal_child_break();
        }
    } else if (cls == IDCMP_GADGETDOWN) {
        g_rp_apen = -1;
        g_rp_bpen = -1;
        g_rp_drmd = -1;
        if (!g_modal && (gad_id == GAD_ID_UP || gad_id == GAD_ID_DOWN)) {
            trigger_scroll_gadget((int)gad_id);
            g_active_gad = (int)gad_id;
            g_gad_ticks = 0;
        }
    } else if (cls == IDCMP_GADGETUP) {
        g_rp_apen = -1;
        g_rp_bpen = -1;
        g_rp_drmd = -1;
        g_active_gad = 0;
    } else if (cls == IDCMP_INTUITICKS) {
        if (g_active_gad != 0) {
            if ((*(const volatile UBYTE *)0xBFE001UL & 0x40U) != 0) {
                g_active_gad = 0;
            } else {
                const UBYTE *ag = (g_active_gad == GAD_ID_UP) ? g_gad_up : g_gad_down;
                if (g_gad_ticks < 3) {
                    g_gad_ticks++;
                } else if ((rd16(ag, GAD_FLAGS) & GFLG_SELECTED) != 0 && in_avail() == 0) {
                    trigger_scroll_gadget(g_active_gad);
                }
            }
        }
    } else if (cls == IDCMP_RAWKEY && !(code & 0x80) && g_con_open) {
        UBYTE ie[22];
        char kbuf[16];
        long kn;
        memset(ie, 0, sizeof(ie));
        ie[4] = IECLASS_RAWKEY;
        wr16(ie, 6, code);
        wr16(ie, 8, qual);
        wr32(ie, 10, dead);
        kn = ami_rawkeyconvert(g_con_req->io_Device, (struct InputEvent *)ie, kbuf, (long)sizeof(kbuf), NULL);
        if (kn > 0) {
            if (kn == 1 && kbuf[0] == 0x03 && trigger_break_if_child())
                return;
            in_push_str(kbuf, (int)kn);
        }
    } else if (cls == IDCMP_NEWSIZE) {
        g_rp_apen = -1;
        g_rp_bpen = -1;
        g_rp_drmd = -1;
        if (!snap_window_to_grid()) {
            term_update_geometry(0);
            cursor_draw();
        }
    }
}

static void satisfy_pending_input(void) {
    if (g_pending_wait && in_avail() > 0) {
        if (g_tmr_active) {
            ami_abortio(g_tmr_req);
            ami_waitio(g_tmr_req);
            g_tmr_active = 0;
        }
        reply_packet(g_pending_wait, DOSTRUE, 0);
        g_pending_wait = NULL;
    }

    if (g_pending_read) {
        char *dst = (char *)g_pending_read->dp_Arg2;
        long want = g_pending_read->dp_Arg3;
        if (g_raw_mode) {
            long got = 0;
            while (got < want && in_avail() > 0)
                dst[got++] = (char)in_pop();
            if (got > 0 || g_closed || g_closing) {
                reply_packet(g_pending_read, got, 0);
                g_pending_read = NULL;
            }
        } else {
            while (in_avail() > 0) {
                char ch = (char)in_pop();
                if (ch == '\r' || ch == '\n') {
                    term_put_bytes("\n", 1);
                    if (g_line_len < LINE_BUF_SIZE)
                        g_line_buf[g_line_len++] = '\n';
                    {
                        long n = (g_line_len < want) ? g_line_len : want;
                        memcpy(dst, g_line_buf, (size_t)n);
                        g_line_len = 0;
                        reply_packet(g_pending_read, n, 0);
                        g_pending_read = NULL;
                        return;
                    }
                } else if (ch == '\b' && g_line_len > 0) {
                    g_line_len--;
                    term_put_bytes("\b \b", 3);
                } else if (ch >= 32 && g_line_len < LINE_BUF_SIZE - 1) {
                    g_line_buf[g_line_len++] = ch;
                    term_put_bytes(&ch, 1);
                }
            }
            if (g_closing && g_pending_read) {
                reply_packet(g_pending_read, 0, 0);
                g_pending_read = NULL;
            }
        }
    }
}

static int ends_with_ci(const char *s, const char *ext) {
    size_t sl = strlen(s);
    size_t el = strlen(ext);
    size_t i;
    if (sl < el)
        return 0;
    for (i = 0; i < el; i++) {
        char a = s[sl - el + i];
        char b = ext[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b)
            return 0;
    }
    return 1;
}

static void term_puts(const char *s) {
    term_put_bytes(s, (long)strlen(s));
}

static void strip_eol(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r'))
        s[--n] = '\0';
}

static int is_pano_cmd(const char *cmd) {
    return ends_with_ci(cmd, ":pano") || ends_with_ci(cmd, "/pano") ||
           ends_with_ci(cmd, "pano") && strlen(cmd) == 4;
}

static void res_append(long rc, long dsec) {
    int n;
    if (g_res_len >= (int)sizeof(g_res_buf) - 24)
        return;
    n = sprintf(g_res_buf + g_res_len, "%ld %ld\n", rc, dsec);
    if (n > 0)
        g_res_len += n;
}

static void write_res_file(void) {
    FILE *f = fopen("DOLCE.RES", "w");
    if (f) {
        if (g_res_len > 0)
            fwrite(g_res_buf, 1, (size_t)g_res_len, f);
        fclose(f);
    }
    g_res_written = 1;
}

static int load_chain(void) {
    FILE *f = fopen("DOLCE.CHN", "r");
    char line[300];
    if (!f)
        return 0;
    g_chain_count = 0;
    g_chain_idx = 0;
    g_chain_failed = 0;
    g_res_len = 0;
    g_res_buf[0] = '\0';
    g_res_written = 0;
    while (g_chain_count < MAX_CHAIN && fgets(line, (int)sizeof(line), f)) {
        char *p = line;
        char *tab;
        ChainStep *st;
        strip_eol(line);
        if (p[0] == '\0')
            continue;
        st = &g_chain[g_chain_count++];
        st->kind = *p++;
        if (*p == ' ')
            p++;
        tab = strchr(p, '\t');
        if (tab) {
            *tab = '\0';
            strncpy(st->cmd, p, sizeof(st->cmd) - 1);
            st->cmd[sizeof(st->cmd) - 1] = '\0';
            strncpy(st->args, tab + 1, sizeof(st->args) - 1);
            st->args[sizeof(st->args) - 1] = '\0';
        } else {
            strncpy(st->cmd, p, sizeof(st->cmd) - 1);
            st->cmd[sizeof(st->cmd) - 1] = '\0';
            st->args[0] = '\0';
        }
    }
    fclose(f);
    remove("DOLCE.CHN");
    return g_chain_count > 0;
}

static int launch_child(const char *cmd) {
    ULONG np_tags[21];
    long cwd_lock;
    long nil_in;
    long nil_out;
    int ti = 0, ni = 0;
    size_t clen;
    APTR proc;

    if (g_tmr_active) {
        ami_abortio(g_tmr_req);
        ami_waitio(g_tmr_req);
        g_tmr_active = 0;
    }
    g_pending_wait = NULL;
    g_pending_read = NULL;
    g_raw_mode = 0;
    g_line_len = 0;
    g_sig_port = NULL;
    set_modal_mode(0);

    clen = strlen(cmd);
    if (clen >= sizeof(g_launch_cmd))
        clen = sizeof(g_launch_cmd) - 1;
    memcpy(g_launch_cmd, cmd, clen);
    g_launch_cmd[clen] = '\0';

    g_sys_tags[ti++] = SYS_Input;      g_sys_tags[ti++] = (ULONG)MKBADDR(g_fh_in);
    g_sys_tags[ti++] = SYS_Output;     g_sys_tags[ti++] = (ULONG)MKBADDR(g_fh_out);
    g_sys_tags[ti++] = SYS_Asynch;     g_sys_tags[ti++] = (ULONG)DOSFALSE;
    g_sys_tags[ti++] = NP_StackSize;   g_sys_tags[ti++] = 65536UL;
    g_sys_tags[ti++] = NP_ConsoleTask; g_sys_tags[ti++] = (ULONG)g_pkt_port;
    g_sys_tags[ti++] = NP_WindowPtr;   g_sys_tags[ti++] = (ULONG)g_win;
    g_sys_tags[ti]   = TAG_DONE;

    memset(&g_launch_msg, 0, sizeof(g_launch_msg));
    g_launch_msg.ln_Type = NT_MESSAGE;
    g_launch_msg.mn_Length = (UWORD)sizeof(g_launch_msg);
    g_launch_rc = -1L;

    wr16(g_launch_stub, 0, 0x2C7CU);  wr32(g_launch_stub, 2, (ULONG)g_dosbase);
    wr16(g_launch_stub, 6, 0x4EAEU);  wr16(g_launch_stub, 8, 0xFE14U);  /* Cli() */
    wr16(g_launch_stub, 10, 0x4A80U);                                   /* tst.l d0 */
    wr16(g_launch_stub, 12, 0x670AU);                                   /* beq.s +10 */
    wr16(g_launch_stub, 14, 0x2040U);                                   /* movea.l d0,a0 */
    wr16(g_launch_stub, 16, 0x217CU); wr32(g_launch_stub, 18, 16384UL);
    wr16(g_launch_stub, 22, 0x0034U);                                   /* cli_DefaultStack = 64KB */
    wr16(g_launch_stub, 24, 0x223CU); wr32(g_launch_stub, 26, (ULONG)g_launch_cmd);
    wr16(g_launch_stub, 30, 0x243CU); wr32(g_launch_stub, 32, (ULONG)g_sys_tags);
    wr16(g_launch_stub, 36, 0x4EAEU); wr16(g_launch_stub, 38, 0xFDA2U); /* SystemTagList */
    wr16(g_launch_stub, 40, 0x207CU); wr32(g_launch_stub, 42, (ULONG)&g_launch_rc);
    wr16(g_launch_stub, 46, 0x2080U);
    wr16(g_launch_stub, 48, 0x2C78U); wr16(g_launch_stub, 50, 0x0004U);
    wr16(g_launch_stub, 52, 0x4EAEU); wr16(g_launch_stub, 54, 0xFF7CU); /* Forbid */
    wr16(g_launch_stub, 56, 0x207CU); wr32(g_launch_stub, 58, (ULONG)g_io_port);
    wr16(g_launch_stub, 62, 0x227CU); wr32(g_launch_stub, 64, (ULONG)&g_launch_msg);
    wr16(g_launch_stub, 68, 0x4EAEU); wr16(g_launch_stub, 70, 0xFE92U); /* PutMsg */
    wr16(g_launch_stub, 72, 0x4E75U);                                   /* RTS */
    ami_cacheclearu();

    cwd_lock = ami_dup_curdir(g_dosbase);
    nil_in = ami_dos_open(g_dosbase, "NIL:", MODE_OLDFILE);
    nil_out = ami_dos_open(g_dosbase, "NIL:", MODE_NEWFILE);

    np_tags[ni++] = NP_Entry;       np_tags[ni++] = (ULONG)g_launch_stub;
    np_tags[ni++] = NP_StackSize;   np_tags[ni++] = 8192UL;
    np_tags[ni++] = NP_Name;        np_tags[ni++] = (ULONG)"dolce_launch";
    np_tags[ni++] = NP_Cli;         np_tags[ni++] = (ULONG)DOSTRUE;
    np_tags[ni++] = NP_ConsoleTask; np_tags[ni++] = (ULONG)g_pkt_port;
    np_tags[ni++] = NP_WindowPtr;   np_tags[ni++] = (ULONG)g_win;
    if (cwd_lock != 0) {
        np_tags[ni++] = NP_CurrentDir;
        np_tags[ni++] = (ULONG)cwd_lock;
    }
    if (nil_in != 0) {
        np_tags[ni++] = NP_Input;      np_tags[ni++] = (ULONG)nil_in;
        np_tags[ni++] = NP_CloseInput; np_tags[ni++] = (ULONG)DOSTRUE;
    }
    if (nil_out != 0) {
        np_tags[ni++] = NP_Output;      np_tags[ni++] = (ULONG)nil_out;
        np_tags[ni++] = NP_CloseOutput; np_tags[ni++] = (ULONG)DOSTRUE;
    }
    np_tags[ni] = TAG_DONE;

    trace_log("launch", (long)g_ide_state, 0);
    set_child_title(g_launch_cmd);
    if (g_ide_state != IDE_PANO)
        install_break_menu();
    proc = ami_createnewproc(g_dosbase, np_tags);
    if (proc) {
        g_child_proc = proc;
        g_launch_pending = 1;
        return 1;
    }
    if (cwd_lock != 0) ami_dos_unlock(g_dosbase, cwd_lock);
    if (nil_in != 0)   ami_dos_close(g_dosbase, nil_in);
    if (nil_out != 0)  ami_dos_close(g_dosbase, nil_out);
    g_closed = 1;
    return 0;
}

static void launch_initial(void) {
    char cmd[320];
    if (g_selftest_mode) {
        strcpy(cmd, "C:selftest");
        if (g_ide_wait)
            strcat(cmd, " --wait");
        if (g_init_args[0] != '\0') {
            strcat(cmd, " ");
            strcat(cmd, g_init_args);
        }
        g_ide_state = IDE_CHILD;
        set_scroll_gadgets_visible(0);
    } else {
        strcpy(cmd, "C:pano --ide --hybrid");
        if (g_ide_wait)
            strcat(cmd, " --wait");
        if (g_init_args[0] != '\0') {
            strcat(cmd, " ");
            strcat(cmd, g_init_args);
        }
        g_ide_state = IDE_PANO;
        set_scroll_gadgets_visible(1);
    }
    launch_child(cmd);
}

static void enter_wait_key(void) {
    if (g_win) {
        ami_wintofront(g_intbase, g_win);
        ami_activatewin(g_intbase, g_win);
    }
    clear_menus();
    set_window_title("", 0);
    set_scroll_gadgets_visible(0);
    g_in_head = 0;
    g_in_tail = 0;
    g_cur_vis = 1;
    term_puts("Press any key to return...");
    cursor_draw();
    g_ide_state = IDE_WAIT_KEY;
    if (g_auto_pos < g_auto_len)
        in_push(g_auto_keys[g_auto_pos++]);
}

static void advance_chain(void) {
    char cmd[320];
    for (;;) {
        while (g_chain_idx < g_chain_count) {
            ChainStep *st = &g_chain[g_chain_idx++];
            if (st->kind == 'R') {
                if (g_chain_failed) {
                    res_append(-1L, -1L);
                    continue;
                }
                if (st->args[0] != '\0')
                    sprintf(cmd, "%s %s", st->cmd, st->args);
                else
                    strcpy(cmd, st->cmd);
                set_scroll_gadgets_visible(0);
                g_step_t0 = ami_millis();
                g_ide_state = IDE_CHAIN_R;
                launch_child(cmd);
                return;
            } else if (st->kind == 'W') {
                res_append(0L, 0L);
                if (!g_chain_failed) {
                    enter_wait_key();
                    return;
                }
            } else if (st->kind == 'A') {
                write_res_file();
                if (is_pano_cmd(st->cmd)) {
                    if (strstr(st->args, "--hybrid") == NULL) {
                        if (st->args[0] != '\0')
                            sprintf(cmd, "%s --hybrid %s", st->cmd, st->args);
                        else
                            sprintf(cmd, "%s --hybrid", st->cmd);
                    } else if (st->args[0] != '\0') {
                        sprintf(cmd, "%s %s", st->cmd, st->args);
                    } else {
                        strcpy(cmd, st->cmd);
                    }
                    g_ide_state = IDE_PANO;
                    set_scroll_gadgets_visible(1);
                } else {
                    if (st->args[0] != '\0')
                        sprintf(cmd, "%s %s", st->cmd, st->args);
                    else
                        strcpy(cmd, st->cmd);
                    g_ide_state = IDE_CHILD;
                    set_scroll_gadgets_visible(0);
                }
                launch_child(cmd);
                return;
            }
        }
        if (!g_res_written)
            write_res_file();
        if (!load_chain()) {
            g_closed = 1;
            return;
        }
    }
}

static void ide_on_child_done(void) {
    if (g_closing || !g_ide_mode) {
        g_closed = 1;
        return;
    }
    if (g_ide_state == IDE_CHAIN_R) {
        long dsec = (ami_millis() - g_step_t0) / 100L;
        if (dsec < 0L)
            dsec = 0L;
        res_append(g_launch_rc, dsec);
        if (g_launch_rc != 0L)
            g_chain_failed = 1;
        advance_chain();
        return;
    }
    if (g_ide_state == IDE_PANO || g_ide_state == IDE_CHILD) {
        if (load_chain())
            advance_chain();
        else
            g_closed = 1;
        return;
    }
    g_closed = 1;
}

static void poll_win_port(void) {
    struct IntuiMessage *im;
    if (!g_win_port)
        return;
    while ((im = (struct IntuiMessage *)ami_getmsg(g_win_port)) != NULL)
        handle_idcmp(im);
}

static void poll_io_port(void) {
    struct Message *msg;
    while ((msg = ami_getmsg(g_io_port)) != NULL) {
        if (msg == &g_launch_msg) {
            g_launch_pending = 0;
            g_child_proc = NULL;
            trace_log("launch_done", g_launch_rc, (long)g_ide_state);
            ide_on_child_done();
        } else if (msg == (struct Message *)g_tmr_req) {
            g_tmr_active = 0;
            if (g_pending_wait) {
                reply_packet(g_pending_wait, DOSFALSE, 0);
                g_pending_wait = NULL;
            }
        }
    }
}

static void dump_test_snapshot(void) {
    FILE *f;
    const UBYTE *wp = (const UBYTE *)g_win;
    const UBYTE *scr;
    const UBYTE *w;
    int r, wcnt = 0;
    long p_hdr, p_body;
    if (g_auto_len <= 0 || !wp)
        return;
    f = fopen("DH0:dolce_screen.txt", "w");
    if (!f)
        return;
    scr = (const UBYTE *)rd32(wp, 46);
    w = scr ? (const UBYTE *)rd32(scr, 4) : NULL;
    while (w && wcnt < 16) {
        const char *t = (const char *)rd32(w, 32);
        ULONG flg = rd32(w, WIN_FLAGS);
        ULONG ms = rd32(w, WIN_MENUSTRIP);
        fprintf(f, "WIN[%d] ptr=%lu active=%d menu=%lu title=%s\n",
                wcnt, (unsigned long)w, (flg & 0x2000UL) ? 1 : 0,
                (unsigned long)ms, t ? t : "(null)");
        wcnt++;
        w = (const UBYTE *)rd32(w, 0);
    }
    p_hdr = ami_gfx_readpixel(g_gfxbase, g_rp, (long)(g_origin_x + g_font_w * 20), (long)(g_origin_y + 1));
    p_body = ami_gfx_readpixel(g_gfxbase, g_rp, (long)(g_origin_x + g_font_w * 60), (long)(g_origin_y + g_font_h + 1));
    {
        const UBYTE *g = (const UBYTE *)rd32(wp, WIN_FIRSTGADGET);
        APTR brp = (APTR)rd32(wp, WIN_BORDERRPORT);
        int win_w = (int)rd16(wp, WIN_WIDTH);
        int win_h = (int)rd16(wp, WIN_HEIGHT);
        int up_cx = win_w + (int)(WORD)rd16(g_gad_up, GAD_LEFT) - 1 + ((int)rd16(g_gad_up, GAD_WIDTH) / 2);
        int up_cy = win_h + (int)(WORD)rd16(g_gad_up, GAD_TOP) - 1 + ((int)rd16(g_gad_up, GAD_HEIGHT) / 2);
        int dn_cy = win_h + (int)(WORD)rd16(g_gad_down, GAD_TOP) - 1 + ((int)rd16(g_gad_down, GAD_HEIGHT) / 2);
        long p_up = brp ? ami_gfx_readpixel(g_gfxbase, brp, (long)up_cx, (long)up_cy) : -1L;
        long p_dn = brp ? ami_gfx_readpixel(g_gfxbase, brp, (long)up_cx, (long)dn_cy) : -1L;
        while (g) {
            fprintf(f, "GAD id=%u type=0x%x flg=0x%x L=%d T=%d W=%d H=%d\n",
                    (unsigned)rd16(g, GAD_ID), (unsigned)rd16(g, GAD_TYPE),
                    (unsigned)rd16(g, GAD_FLAGS),
                    (int)(WORD)rd16(g, GAD_LEFT), (int)(WORD)rd16(g, GAD_TOP),
                    (int)(WORD)rd16(g, GAD_WIDTH), (int)(WORD)rd16(g, GAD_HEIGHT));
            g = (const UBYTE *)rd32(g, GAD_NEXT);
        }
        fprintf(f, "SCROLL_PIX up(%d,%d)=%ld dn(%d,%d)=%ld\n",
                up_cx, up_cy, p_up, up_cx, dn_cy, p_dn);
    }
    fprintf(f, "GRID %dx%d inner=%dx%d rem=%dx%d spr_dma=%d hdr_pen=%ld body_pen=%ld\n",
            g_cols, g_rows, g_inner_w, g_inner_h,
            g_inner_w % g_font_w, g_inner_h % g_font_h,
            (rd16((const UBYTE *)0xDFF002UL, 0) & 0x0020U) ? 1 : 0,
            p_hdr, p_body);
    for (r = 0; r < g_rows; r++) {
        fwrite(g_cells[r], 1, (size_t)g_cols, f);
        fputc('\n', f);
    }
    fclose(f);
}

static void handle_dos_packet(struct DosPacket *pkt) {
    switch (pkt->dp_Type) {
    case ACTION_WRITE:
        if (pkt->dp_Port)
            g_sig_port = pkt->dp_Port;
        if (!g_closing && !(g_quiet && g_ide_state == IDE_CHAIN_R))
            term_put_bytes((const char *)pkt->dp_Arg2, pkt->dp_Arg3);
        reply_packet(pkt, pkt->dp_Arg3, 0);
        break;
    case ACTION_READ:
        if (pkt->dp_Port)
            g_sig_port = pkt->dp_Port;
        poll_win_port();
        poll_io_port();
        g_pending_read = pkt;
        satisfy_pending_input();
        break;
    case ACTION_WAIT_CHAR:
        poll_win_port();
        poll_io_port();
        if (in_avail() == 0 && g_raw_mode && pkt->dp_Arg1 > 0 &&
            g_auto_armed > 0 && g_auto_pos < g_auto_len) {
            g_auto_armed--;
            if (g_auto_armed == 0) {
                UBYTE ak = g_auto_keys[g_auto_pos++];
                if (g_auto_pos == 1 || g_auto_pos == g_auto_len)
                    dump_test_snapshot();
                if (ak == 0xF1U) {
                    trigger_scroll_gadget(GAD_ID_UP);
                    g_auto_armed = 3;
                } else if (ak == 0xF2U) {
                    trigger_scroll_gadget(GAD_ID_DOWN);
                    g_auto_armed = 3;
                } else if (ak & 0x80) {
                    UWORD mc = (UWORD)((((UWORD)(ak & 0x0FU)) << 5) | ((UWORD)((ak >> 4) & 0x07U)));
                    handle_menupick(mc);
                } else {
                    in_push(ak);
                }
            }
        }
        if (in_avail() > 0) {
            reply_packet(pkt, DOSTRUE, 0);
        } else if (pkt->dp_Arg1 <= 1000L) {
            reply_packet(pkt, DOSFALSE, 0);
        } else {
            if (g_tmr_active) {
                ami_abortio(g_tmr_req);
                ami_waitio(g_tmr_req);
                g_tmr_active = 0;
            }
            g_pending_wait = pkt;
            g_tmr_req->tr_command = TR_ADDREQUEST;
            g_tmr_req->tr_time.tv_secs = (ULONG)pkt->dp_Arg1 / 1000000UL;
            g_tmr_req->tr_time.tv_micro = (ULONG)pkt->dp_Arg1 % 1000000UL;
            ami_sendio(g_tmr_req);
            g_tmr_active = 1;
        }
        break;
    case ACTION_SCREEN_MODE:
        g_raw_mode = (pkt->dp_Arg1 != 0);
        if (g_raw_mode)
            g_auto_armed = 3;
        reply_packet(pkt, DOSTRUE, 0);
        break;
    case ACTION_IS_INTERACTIVE:
    case ACTION_FLUSH:
        reply_packet(pkt, DOSTRUE, 0);
        break;
    case ACTION_CHANGE_SIGNAL: {
        APTR old_sig = g_sig_port;
        if (pkt->dp_Arg2)
            g_sig_port = (APTR)pkt->dp_Arg2;
        reply_packet(pkt, DOSTRUE, (long)old_sig);
        break;
    }
    case ACTION_DISK_INFO: {
        UBYTE *id = (UBYTE *)BADDR(pkt->dp_Arg1);
        if (id) {
            memset(id, 0, 36);
            wr32(id, 24, 0x434F4E00UL);     /* 'CON\0' */
            wr32(id, 28, (ULONG)g_win);     /* id_VolumeNode = Window * */
            wr32(id, 32, (ULONG)g_con_req); /* id_InUse */
        }
        reply_packet(pkt, DOSTRUE, 0);
        break;
    }
    case ACTION_FINDUPDATE:
    case ACTION_FINDINPUT:
    case ACTION_FINDOUTPUT: {
        struct FileHandle *new_fh = (struct FileHandle *)BADDR(pkt->dp_Arg1);
        new_fh->fh_Port = DOSTRUE;
        new_fh->fh_Type = g_pkt_port;
        g_open_fhs++;
        reply_packet(pkt, DOSTRUE, 0);
        break;
    }
    case ACTION_END:
        if (g_open_fhs > 0)
            g_open_fhs--;
        reply_packet(pkt, DOSTRUE, 0);
        break;
    default:
        trace_log("unk_pkt", pkt->dp_Type, pkt->dp_Arg1);
        reply_packet(pkt, DOSFALSE, ERROR_ACTION_NOT_KNOWN);
        break;
    }
}

static void parse_auto_keys(const char *spec) {
    int i = 0;
    g_auto_len = 0;
    g_auto_pos = 0;
    while (spec[i] && g_auto_len < (int)sizeof(g_auto_keys)) {
        if (spec[i] == '^' && spec[i + 1]) {
            g_auto_keys[g_auto_len++] = (UBYTE)(spec[i + 1] & 0x1F);
            i += 2;
        } else if (spec[i] == '#' && (spec[i + 1] == 'U' || spec[i + 1] == 'D')) {
            g_auto_keys[g_auto_len++] = (UBYTE)(spec[i + 1] == 'U' ? 0xF1U : 0xF2U);
            i += 2;
        } else if (spec[i] == '@' &&
                   spec[i + 1] >= '0' && spec[i + 1] <= '7' &&
                   spec[i + 2] == ',' &&
                   spec[i + 3] >= '0' && spec[i + 3] <= '9') {
            int m = spec[i + 1] - '0';
            int it = spec[i + 3] - '0';
            g_auto_keys[g_auto_len++] = (UBYTE)(0x80U | ((unsigned)m << 4) | (unsigned)it);
            i += 4;
        } else {
            g_auto_keys[g_auto_len++] = (UBYTE)spec[i++];
        }
    }
}

int main(void) {
    static char cmd_buf[256];
    static char arg_tmp[256];
    UBYTE nw[NW_SIZE];
    struct MsgPort *win_port;
    unsigned long wait_mask;
    int argc = sysargc();
    int argi = 1;
    int rc = 20;

    cmd_buf[0] = '\0';
    g_init_args[0] = '\0';
    while (argi < argc && sysargv(argi, arg_tmp, (int)sizeof(arg_tmp)) > 0) {
        if (strcmp(arg_tmp, "--keys") == 0 && argi + 1 < argc) {
            if (sysargv(argi + 1, arg_tmp, (int)sizeof(arg_tmp)) > 0)
                parse_auto_keys(arg_tmp);
            argi += 2;
        } else if (strcmp(arg_tmp, "--wait") == 0) {
            g_ide_wait = 1;
            argi++;
        } else if (strcmp(arg_tmp, "--selftest") == 0) {
            g_selftest_mode = 1;
            argi++;
        } else if (strcmp(arg_tmp, "--quiet") == 0) {
            g_quiet = 1;
            argi++;
        } else if (strcmp(arg_tmp, "-c") == 0 && argi + 1 < argc) {
            size_t pos = 0;
            int k;
            g_ide_mode = 0;
            for (k = argi + 1; k < argc; k++) {
                int alen = sysargv(k, arg_tmp, (int)sizeof(arg_tmp));
                if (alen <= 0)
                    continue;
                if (pos > 0 && pos + 1 < sizeof(cmd_buf))
                    cmd_buf[pos++] = ' ';
                if (pos + (size_t)alen >= sizeof(cmd_buf))
                    alen = (int)(sizeof(cmd_buf) - 1 - pos);
                if (alen > 0) {
                    memcpy(cmd_buf + pos, arg_tmp, (size_t)alen);
                    pos += (size_t)alen;
                }
            }
            cmd_buf[pos] = '\0';
            argi = argc;
            break;
        } else {
            size_t cur = strlen(g_init_args);
            size_t alen = strlen(arg_tmp);
            if (cur > 0 && cur + 1 < sizeof(g_init_args))
                g_init_args[cur++] = ' ';
            if (cur + alen < sizeof(g_init_args)) {
                memcpy(g_init_args + cur, arg_tmp, alen);
                g_init_args[cur + alen] = '\0';
            }
            argi++;
        }
    }
    if (g_auto_len > 0) {
        FILE *tf = fopen("DH0:dolce_trace.log", "a");
        if (tf) {
            fprintf(tf, "--- mode=%d st=%d args=%s cmd=%s (auto=%d) ---\n",
                    g_ide_mode, g_selftest_mode, g_init_args, cmd_buf, g_auto_len);
            fclose(tf);
        }
    }

    g_intbase = ami_openlib("intuition.library", 36L);
    g_gfxbase = ami_openlib("graphics.library", 36L);
    g_dosbase = ami_openlib("dos.library", 36L);
    trace_log("libs", (long)g_intbase, (long)g_gfxbase);
    if (!g_intbase || !g_gfxbase || !g_dosbase)
        goto cleanup;

    g_pkt_port = create_port();
    g_io_port = create_port();
    g_con_req = (struct IOStdReq *)ami_allocmem((long)sizeof(struct IOStdReq), (long)(MEMF_PUBLIC | MEMF_CLEAR));
    g_tmr_req = (struct TimeRequest *)ami_allocmem((long)sizeof(struct TimeRequest), (long)(MEMF_PUBLIC | MEMF_CLEAR));
    g_fh_in = (struct FileHandle *)ami_allocdosobj(g_dosbase, 0L, NULL);
    g_fh_out = (struct FileHandle *)ami_allocdosobj(g_dosbase, 0L, NULL);
    if (!g_pkt_port || !g_io_port || !g_con_req || !g_tmr_req || !g_fh_in || !g_fh_out)
        goto cleanup;

    memset(nw, 0, sizeof(nw));
    wr16(nw, NW_WIDTH, 640);
    wr16(nw, NW_HEIGHT, 256);
    nw[NW_DETAILPEN] = 0;
    nw[NW_BLOCKPEN] = 1;
    wr32(nw, NW_IDCMPFLAGS, IDCMP_MENUPICK | IDCMP_CLOSEWINDOW | IDCMP_RAWKEY |
                            IDCMP_NEWSIZE | IDCMP_GADGETDOWN | IDCMP_GADGETUP | IDCMP_INTUITICKS);
    wr32(nw, NW_FLAGS, WFLG_SIZEGADGET | WFLG_DRAGBAR | WFLG_DEPTHGADGET |
                       WFLG_CLOSEGADGET | WFLG_NOCAREREFRESH | WFLG_RMBTRAP | WFLG_ACTIVATE);
    wr32(nw, NW_TITLE, (ULONG)g_win_title);
    wr16(nw, NW_MINWIDTH, 320);
    wr16(nw, NW_MINHEIGHT, 128);
    wr16(nw, NW_MAXWIDTH, 1024);
    wr16(nw, NW_MAXHEIGHT, 1024);
    wr16(nw, NW_TYPE, WBENCHSCREEN);

    g_win = ami_openwindow(g_intbase, (struct NewWindow *)nw);
    if (!g_win) {
        wr16(nw, NW_HEIGHT, 200);
        g_win = ami_openwindow(g_intbase, (struct NewWindow *)nw);
    }
    trace_log("win", (long)g_win, 0);
    if (!g_win)
        goto cleanup;

    term_update_geometry(1);
    snap_window_to_grid();
    attach_scroll_gadgets();
    cursor_draw();

    /* Open headless CONU_LIBRARY (-1) solely for RawKeyConvert keymap translation */
    if (ami_opendev("console.device", CONU_LIBRARY, g_con_req, 0L) == 0)
        g_con_open = 1;
    trace_log("conlib", g_con_open, (long)g_cols);

    set_reply_port(&g_tmr_req->tr_node_msg, g_io_port);
    if (ami_opendev("timer.device", 0L, g_tmr_req, 0L) != 0)
        goto cleanup;
    g_tmr_open = 1;

    g_fh_in->fh_Port = DOSTRUE;
    g_fh_in->fh_Type = g_pkt_port;
    g_fh_in->fh_Pos = -1L;
    g_fh_in->fh_End = -1L;
    g_fh_out->fh_Port = DOSTRUE;
    g_fh_out->fh_Type = g_pkt_port;
    g_fh_out->fh_Pos = -1L;
    g_fh_out->fh_End = -1L;

    ami_wintofront(g_intbase, g_win);
    ami_activatewin(g_intbase, g_win);

    if (g_ide_mode) {
        term_puts(g_selftest_mode ? "Loading selftest...\n" : "Loading pano...\n");
        launch_initial();
    } else if (cmd_buf[0] != '\0') {
        g_ide_state = IDE_NONE;
        launch_child(cmd_buf);
    } else {
        g_closed = 1;
    }

    win_port = (struct MsgPort *)rd32((const UBYTE *)g_win, WIN_USERPORT);
    g_win_port = win_port;
    wait_mask = (1UL << ((const UBYTE *)win_port)[MP_SIGBIT]) |
                (1UL << ((const UBYTE *)g_pkt_port)[MP_SIGBIT]) |
                (1UL << ((const UBYTE *)g_io_port)[MP_SIGBIT]);

    while (!g_closed || g_launch_pending) {
        struct Message *msg;
        poll_win_port();
        poll_io_port();
        while ((msg = ami_getmsg(g_pkt_port)) != NULL) {
            handle_dos_packet(msg_to_pkt(msg));
            poll_win_port();
            poll_io_port();
        }
        satisfy_pending_input();
        if (g_ide_state == IDE_WAIT_KEY) {
            if (g_closing) {
                g_closed = 1;
            } else if (in_avail() > 0) {
                (void)in_pop();
                term_puts("\n");
                advance_chain();
            }
        }
        if (!g_closed || g_launch_pending)
            ami_wait(wait_mask);
    }

    trace_log("exit", (long)g_open_fhs, (long)g_closed);
    rc = 0;

cleanup:
    clear_menus();
    g_win_port = NULL;
    if (g_tmr_active && g_tmr_req) { ami_abortio(g_tmr_req); ami_waitio(g_tmr_req); }
    if (g_tmr_open && g_tmr_req)   ami_closedev(g_tmr_req);
    if (g_con_open && g_con_req)   ami_closedev(g_con_req);
    if (g_win && g_intbase)        ami_closewindow(g_intbase, g_win);
    if (g_fh_out && g_dosbase)     ami_freedosobj(g_dosbase, 0L, g_fh_out);
    if (g_fh_in && g_dosbase)      ami_freedosobj(g_dosbase, 0L, g_fh_in);
    if (g_tmr_req)                 ami_freemem(g_tmr_req, (long)sizeof(struct TimeRequest));
    if (g_con_req)                 ami_freemem(g_con_req, (long)sizeof(struct IOStdReq));
    delete_port(g_io_port);
    delete_port(g_pkt_port);
    if (g_dosbase) ami_closelib(g_dosbase);
    if (g_gfxbase) ami_closelib(g_gfxbase);
    if (g_intbase) ami_closelib(g_intbase);
    return rc;
}
