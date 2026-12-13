/* amiga_os.h - Minimal AmigaOS 2.0+/3.x struct and constant definitions for amicon */
#ifndef AMIGA_OS_H
#define AMIGA_OS_H

typedef unsigned char  UBYTE;
typedef signed char    BYTE;
typedef unsigned short UWORD;
typedef short          WORD;
typedef unsigned long  ULONG;
typedef long           LONG;
typedef void          *APTR;
typedef unsigned long  BPTR;
typedef unsigned long  BSTR;

#define DOSTRUE  (-1L)
#define DOSFALSE (0L)
#define BADDR(b) ((APTR)((ULONG)(b) << 2))
#define MKBADDR(p) ((BPTR)((ULONG)(p) >> 2))

/* Exec lists & messages */
struct Node {
    struct Node *ln_Succ;
    struct Node *ln_Pred;
    UBYTE ln_Type;
    BYTE  ln_Pri;
    UWORD ln_Name_hi;
    UWORD ln_Name_lo;
};

struct List {
    struct Node *lh_Head;
    struct Node *lh_Tail;
    struct Node *lh_TailPred;
    UBYTE lh_Type;
    UBYTE l_pad;
};

struct MsgPort {
    struct Node mp_Node;
    UBYTE mp_Flags;
    UBYTE mp_SigBit;
    APTR  mp_SigTask;
    struct List mp_MsgList;
};

struct Message {
    struct Node *ln_Succ;
    struct Node *ln_Pred;
    UBYTE ln_Type;
    BYTE  ln_Pri;
    UWORD ln_Name_hi;
    UWORD ln_Name_lo;
    UWORD mn_ReplyPort_hi;
    UWORD mn_ReplyPort_lo;
    UWORD mn_Length;
};

struct IOStdReq {
    struct Message io_Message;
    APTR  io_Device;
    APTR  io_Unit;
    UWORD io_Command;
    UBYTE io_Flags;
    BYTE  io_Error;
    ULONG io_Actual;
    ULONG io_Length;
    APTR  io_Data;
    ULONG io_Offset;
};

struct TimeVal {
    ULONG tv_secs;
    ULONG tv_micro;
};

struct TimeRequest {
    struct Message tr_node_msg;
    APTR  tr_device;
    APTR  tr_unit;
    UWORD tr_command;
    UBYTE tr_flags;
    BYTE  tr_error;
    struct TimeVal tr_time;
};

#define CMD_READ       2
#define CMD_WRITE      3
#define TR_ADDREQUEST  9
#define MEMF_PUBLIC    (1UL << 0)
#define MEMF_CLEAR     (1UL << 16)
#define NT_MSGPORT     4
#define NT_MESSAGE     5
#define PA_SIGNAL      0

/* AmigaDOS packets & FileHandle */
struct DosPacket {
    struct Message *dp_Link;
    struct MsgPort *dp_Port;
    LONG dp_Type;
    LONG dp_Res1;
    LONG dp_Res2;
    LONG dp_Arg1;
    LONG dp_Arg2;
    LONG dp_Arg3;
    LONG dp_Arg4;
    LONG dp_Arg5;
    LONG dp_Arg6;
    LONG dp_Arg7;
};

struct StandardPacket {
    struct Message   sp_Msg;
    struct DosPacket sp_Pkt;
};

struct FileHandle {
    struct Message *fh_Link;
    LONG            fh_Port;
    struct MsgPort *fh_Type;
    LONG fh_Buf;
    LONG fh_Pos;
    LONG fh_End;
    LONG fh_Func1;
    LONG fh_Func2;
    LONG fh_Func3;
    LONG fh_Arg1;
    LONG fh_Arg2;
};

#define ACTION_FINDUPDATE     1004L
#define ACTION_FINDINPUT      1005L
#define ACTION_FINDOUTPUT     1006L
#define ACTION_END            1007L
#define ACTION_READ           82L
#define ACTION_WRITE          87L
#define ACTION_WAIT_CHAR      20L
#define ACTION_FLUSH          27L
#define ACTION_SCREEN_MODE    994L
#define ACTION_CHANGE_SIGNAL  995L
#define ACTION_IS_INTERACTIVE 1029L
#define ACTION_DISK_INFO      25L

#define ERROR_ACTION_NOT_KNOWN 209L

/* SystemTagList & CreateNewProc tags */
#define TAG_DONE     0UL
#define SYS_Input    0x80000021UL
#define SYS_Output   0x80000022UL
#define SYS_Asynch   0x80000023UL
#define NP_Entry       0x800003EBUL
#define NP_Input       0x800003ECUL
#define NP_Output      0x800003EDUL
#define NP_CloseInput  0x800003EEUL
#define NP_CloseOutput 0x800003EFUL
#define NP_CurrentDir  0x800003F2UL
#define NP_StackSize   0x800003F3UL
#define NP_Name        0x800003F4UL
#define NP_ConsoleTask 0x800003F6UL
#define NP_WindowPtr   0x800003F7UL
#define NP_Cli         0x800003FAUL

#define MODE_OLDFILE   1005L
#define MODE_NEWFILE   1006L

/* Intuition Window, Menus, IDCMP */
struct TextFont {
    struct Message tf_Message;
    UWORD tf_YSize;
    UBYTE tf_Style;
    UBYTE tf_Flags;
    UWORD tf_XSize;
    UWORD tf_Baseline;
    UWORD tf_BoldSmear;
    UWORD tf_Accessors;
    UBYTE tf_LoChar;
    UBYTE tf_HiChar;
    APTR  tf_CharData;
    UWORD tf_Modulo;
    APTR  tf_CharLoc;
    APTR  tf_CharSpace;
    APTR  tf_CharKern;
};

/* AmigaOS 68k struct IntuiText (20 bytes) */
struct IntuiText {
    UBYTE FrontPen;
    UBYTE BackPen;
    UBYTE DrawMode;
    UBYTE _pad;
    WORD  LeftEdge;
    WORD  TopEdge;
    APTR  ITextFont;
    UBYTE *IText;
    struct IntuiText *NextText;
};

/* AmigaOS 68k struct MenuItem (34 bytes, 2-byte aligned via UWORD pairs) */
struct MenuItem {
    UWORD NextItem_hi;
    UWORD NextItem_lo;
    WORD  LeftEdge;
    WORD  TopEdge;
    WORD  Width;
    WORD  Height;
    UWORD Flags;
    UWORD MutualExclude_hi;
    UWORD MutualExclude_lo;
    UWORD ItemFill_hi;
    UWORD ItemFill_lo;
    UWORD SelectFill_hi;
    UWORD SelectFill_lo;
    BYTE  Command;
    UBYTE _pad;
    UWORD SubItem_hi;
    UWORD SubItem_lo;
    UWORD NextSelect;
};

/* AmigaOS 68k struct Menu (30 bytes, 2-byte aligned via UWORD pairs) */
struct Menu {
    UWORD NextMenu_hi;
    UWORD NextMenu_lo;
    WORD  LeftEdge;
    WORD  TopEdge;
    WORD  Width;
    WORD  Height;
    UWORD Flags;
    UWORD MenuName_hi;
    UWORD MenuName_lo;
    UWORD FirstItem_hi;
    UWORD FirstItem_lo;
    WORD  JazzX;
    WORD  JazzY;
    WORD  BeatX;
    WORD  BeatY;
};

struct NewWindow {
    WORD  LeftEdge;
    WORD  TopEdge;
    WORD  Width;
    WORD  Height;
    UBYTE DetailPen;
    UBYTE BlockPen;
    ULONG IDCMPFlags;
    ULONG Flags;
    APTR  FirstGadget;
    APTR  CheckMark;
    UBYTE *Title;
    APTR  Screen;
    APTR  BitMap;
    WORD  MinWidth;
    WORD  MinHeight;
    UWORD MaxWidth;
    UWORD MaxHeight;
    UWORD Type;
};

struct Window {
    struct Window *NextWindow;
    WORD  LeftEdge;
    WORD  TopEdge;
    WORD  Width;
    WORD  Height;
    WORD  MouseY;
    WORD  MouseX;
    WORD  MinWidth;
    WORD  MinHeight;
    UWORD MaxWidth;
    UWORD MaxHeight;
    ULONG Flags;
    struct Menu *MenuStrip;
    UBYTE *Title;
    APTR  FirstRequest;
    APTR  DMRequest;
    WORD  ReqCount;
    APTR  WScreen;
    APTR  RPort;
    BYTE  BorderLeft;
    BYTE  BorderTop;
    BYTE  BorderRight;
    BYTE  BorderBottom;
    APTR  BorderRPort;
    APTR  FirstGadget;
    struct Window *Parent;
    struct Window *Descendant;
    APTR  Pointer;
    BYTE  PtrHeight;
    BYTE  PtrWidth;
    BYTE  XOffset;
    BYTE  YOffset;
    ULONG IDCMPFlags;
    struct MsgPort *UserPort;
    struct MsgPort *WindowPort;
    APTR  MessageKey;
    UBYTE DetailPen;
    UBYTE BlockPen;
    APTR  CheckMark;
    UBYTE *ScreenTitle;
    WORD  GZZMouseX;
    WORD  GZZMouseY;
    WORD  GZZWidth;
    WORD  GZZHeight;
    APTR  ExtData;
    APTR  UserData;
    APTR  WLayer;
    struct TextFont *IFont;
};

struct IntuiMessage {
    struct Message ExecMessage;
    ULONG Class;
    UWORD Code;
    UWORD Qualifier;
    APTR  IAddress;
    WORD  MouseX;
    WORD  MouseY;
    ULONG Seconds;
    ULONG Micros;
    struct Window *IDCMPWindow;
    struct IntuiMessage *SpecialLink;
};

struct InputEvent {
    struct InputEvent *ie_NextEvent;
    UBYTE ie_Class;
    UBYTE ie_SubClass;
    UWORD ie_Code;
    UWORD ie_Qualifier;
    APTR  ie_EventAddress;
    ULONG ie_TimeStamp_secs;
    ULONG ie_TimeStamp_micros;
};

#define IECLASS_RAWKEY    1
#define CONU_LIBRARY      (-1L)
#define CONU_STANDARD     0

/* AmigaOS 68k struct Border (16 bytes) */
struct Border {
    WORD  LeftEdge;
    WORD  TopEdge;
    UBYTE FrontPen;
    UBYTE BackPen;
    UBYTE DrawMode;
    BYTE  Count;
    WORD *XY;
    struct Border *NextBorder;
};

#define IDCMP_NEWSIZE      0x00000002UL
#define IDCMP_MOUSEBUTTONS 0x00000008UL
#define IDCMP_MOUSEMOVE    0x00000010UL
#define IDCMP_GADGETDOWN   0x00000020UL
#define IDCMP_GADGETUP     0x00000040UL
#define IDCMP_MENUPICK     0x00000100UL
#define IDCMP_CLOSEWINDOW  0x00000200UL
#define IDCMP_RAWKEY       0x00000400UL
#define IDCMP_INTUITICKS   0x00400000UL

/* Intuition Gadget flags, activations, types, and 68k 44-byte offsets */
#define GFLG_GADGHCOMP     0x0000U
#define GFLG_GADGHBOX      0x0001U
#define GFLG_GADGHIMAGE    0x0002U
#define GFLG_GADGHNONE     0x0003U
#define GFLG_GADGIMAGE     0x0004U
#define GFLG_RELBOTTOM     0x0008U
#define GFLG_RELRIGHT      0x0010U
#define GFLG_SELECTED      0x0080U
#define GFLG_DISABLED      0x0100U

#define GACT_RELVERIFY     0x0001U
#define GACT_IMMEDIATE     0x0002U
#define GACT_RIGHTBORDER   0x0010U

#define GTYP_BOOLGADGET    0x0001U
#define GTYP_SIZING        0x0010U
#define GTYP_SYSTYPEMASK   0x00F0U

#define GAD_NEXT           0
#define GAD_LEFT           4
#define GAD_TOP            6
#define GAD_WIDTH          8
#define GAD_HEIGHT         10
#define GAD_FLAGS          12
#define GAD_ACTIVATION     14
#define GAD_TYPE           16
#define GAD_RENDER         18
#define GAD_SELECT         22
#define GAD_TEXT           26
#define GAD_MUTUAL         30
#define GAD_SPECIAL        34
#define GAD_ID             38
#define GAD_USERDATA       40
#define GAD_SIZE           44

#define WFLG_SIZEGADGET    0x00000001UL
#define WFLG_DRAGBAR       0x00000002UL
#define WFLG_DEPTHGADGET   0x00000004UL
#define WFLG_CLOSEGADGET   0x00000008UL
#define WFLG_REPORTMOUSE   0x00000200UL
#define WFLG_ACTIVATE      0x00001000UL
#define WFLG_RMBTRAP       0x00010000UL
#define WFLG_GIMMEZEROZERO 0x00000400UL
#define WBENCHSCREEN       0x0001

#define JAM1               0
#define JAM2               1
#define COMPLEMENT         2
#define SIGBREAKF_CTRL_C   (1UL << 12)

#define MENUENABLED        0x0001
#define ITEMTEXT           0x0002
#define ITEMENABLED        0x0010
#define HIGHCOMP           0x0040
#define COMMSEQ            0x0004
#define MENUNULL           0xFFFFU
#define MENUNUM(n)         ((n) & 0x1FU)
#define ITEMNUM(n)         (((n) >> 5) & 0x3FU)

#define SELECTDOWN         0x0068U
#define SELECTUP           0x00E8U
#define MENUDOWN           0x0069U
#define MENUUP             0x00E9U
#define MIDDLEDOWN         0x006AU
#define MIDDLEUP           0x00EAU

#endif /* AMIGA_OS_H */
