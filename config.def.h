/* See LICENSE file for copyright and license details. */

static char *font = "Liberation Mono:pixelsize=12:antialias=true:autohint=true";
static int borderpx = 2;

static char *shell = "/bin/sh";
char *utmp = NULL;
char *scroll = NULL;
char *stty_args = "stty raw pass8 nl -echo -iexten -cstopb 38400";

char *vtiden = "\033[?6c";

static float cwscale = 1.0;
static float chscale = 1.0;

wchar_t *worddelimiters = L" ";

static unsigned int doubleclicktimeout = 300;
static unsigned int tripleclicktimeout = 600;

int allowaltscreen = 1;
int allowwindowops = 0;

static double minlatency = 2;
static double maxlatency = 33;

static unsigned int blinktimeout = 800;
static unsigned int cursorthickness = 2;
static int bellvolume = 0;

char *termname = "lt-256color";
unsigned int tabspaces = 8;

static const char *colorname[] = {
	/* 8 normal colors */
	"#000000", "#cd0000", "#00cd00", "#cdcd00",
	"#0000ee", "#cd00cd", "#00cdcd", "#e5e5e5",

	/* 8 bright colors */
	"#7f7f7f", "#ff0000", "#00ff00", "#ffff00",
	"#5c5cff", "#ff00ff", "#00ffff", "#ffffff",

	[255] = 0,

	"#cccccc", /* 256: cursor */
	"#555555", /* 257: reverse cursor */
	"#e5e5e5", /* 258: default foreground */
	"#000000", /* 259: default background */
};

unsigned int defaultfg = 258;
unsigned int defaultbg = 259;
unsigned int defaultcs = 256;
static unsigned int defaultrcs = 257;

static unsigned int cursorshape = 2;

static unsigned int cols = 80;
static unsigned int rows = 24;

static const char *mouseshape = "xterm";
static unsigned int mousefg = 7;
static unsigned int mousebg = 0;
static unsigned int defaultattr = 11;

static uint forcemousemod = ShiftMask;

static MouseShortcut mshortcuts[] = {
	/* mask         button      function  argument             release */
	{ WL_ANY_MOD,   BTN_MIDDLE, selpaste, {.i = 0},            1 },
	{ ShiftMask,    WL_SCROLL_U, ttysend, {.s = "\033[5;2~"},  0 },
	{ WL_ANY_MOD,   WL_SCROLL_U, kscrollup,   {.i = 3},        0 },
	{ ShiftMask,    WL_SCROLL_D, ttysend, {.s = "\033[6;2~"},  0 },
	{ WL_ANY_MOD,   WL_SCROLL_D, kscrolldown, {.i = 3},        0 },
};

#define MODKEY Mod1Mask
#define TERMMOD (ControlMask|ShiftMask)

static Shortcut shortcuts[] = {
	/* mask         keysym              function        argument */
	{ WL_ANY_MOD,   XKB_KEY_Break,      sendbreak,      {.i =  0} },
	{ ControlMask,  XKB_KEY_Print,      toggleprinter,  {.i =  0} },
	{ ShiftMask,    XKB_KEY_Print,      printscreen,    {.i =  0} },
	{ WL_ANY_MOD,   XKB_KEY_Print,      printsel,       {.i =  0} },
	{ TERMMOD,      XKB_KEY_Prior,      zoom,           {.f = +1} },
	{ TERMMOD,      XKB_KEY_Next,       zoom,           {.f = -1} },
	{ TERMMOD,      XKB_KEY_Home,       zoomreset,      {.f =  0} },
	{ ShiftMask,    XKB_KEY_Page_Up,    kscrollup,      {.i = -1} },
	{ ShiftMask,    XKB_KEY_Page_Down,  kscrolldown,    {.i = -1} },
	{ TERMMOD,      XKB_KEY_C,          clipcopy,       {.i =  0} },
	{ TERMMOD,      XKB_KEY_V,          clippaste,      {.i =  0} },
	{ TERMMOD,      XKB_KEY_Y,          selpaste,       {.i =  0} },
	{ ShiftMask,    XKB_KEY_Insert,     selpaste,       {.i =  0} },
	{ TERMMOD,      XKB_KEY_Num_Lock,   numlock,        {.i =  0} },
};

static xkb_keysym_t mappedkeys[] = { -1 };
static uint ignoremod = Mod2Mask;

static Key key[] = {
	/* keysym               mask                      string          appkey appcursor */
	{ XKB_KEY_KP_Home,      ShiftMask,                "\033[2J",       0,   -1},
	{ XKB_KEY_KP_Home,      ShiftMask,                "\033[1;2H",     0,   +1},
	{ XKB_KEY_KP_Home,      WL_ANY_MOD,               "\033[H",        0,   -1},
	{ XKB_KEY_KP_Home,      WL_ANY_MOD,               "\033[1~",       0,   +1},
	{ XKB_KEY_KP_Up,        WL_ANY_MOD,               "\033Ox",       +1,    0},
	{ XKB_KEY_KP_Up,        WL_ANY_MOD,               "\033[A",        0,   -1},
	{ XKB_KEY_KP_Up,        WL_ANY_MOD,               "\033OA",        0,   +1},
	{ XKB_KEY_KP_Down,      WL_ANY_MOD,               "\033Or",       +1,    0},
	{ XKB_KEY_KP_Down,      WL_ANY_MOD,               "\033[B",        0,   -1},
	{ XKB_KEY_KP_Down,      WL_ANY_MOD,               "\033OB",        0,   +1},
	{ XKB_KEY_KP_Left,      WL_ANY_MOD,               "\033Ot",       +1,    0},
	{ XKB_KEY_KP_Left,      WL_ANY_MOD,               "\033[D",        0,   -1},
	{ XKB_KEY_KP_Left,      WL_ANY_MOD,               "\033OD",        0,   +1},
	{ XKB_KEY_KP_Right,     WL_ANY_MOD,               "\033Ov",       +1,    0},
	{ XKB_KEY_KP_Right,     WL_ANY_MOD,               "\033[C",        0,   -1},
	{ XKB_KEY_KP_Right,     WL_ANY_MOD,               "\033OC",        0,   +1},
	{ XKB_KEY_KP_Enter,     WL_ANY_MOD,               "\033OM",       +2,    0},
	{ XKB_KEY_KP_Enter,     WL_ANY_MOD,               "\r",           -1,    0},
	{ XKB_KEY_Up,           ShiftMask,                "\033[1;2A",     0,    0},
	{ XKB_KEY_Up,           Mod1Mask,                 "\033[1;3A",     0,    0},
	{ XKB_KEY_Up,           ControlMask,              "\033[1;5A",     0,    0},
	{ XKB_KEY_Up,           WL_ANY_MOD,               "\033[A",        0,   -1},
	{ XKB_KEY_Up,           WL_ANY_MOD,               "\033OA",        0,   +1},
	{ XKB_KEY_Down,         ShiftMask,                "\033[1;2B",     0,    0},
	{ XKB_KEY_Down,         Mod1Mask,                 "\033[1;3B",     0,    0},
	{ XKB_KEY_Down,         ControlMask,              "\033[1;5B",     0,    0},
	{ XKB_KEY_Down,         WL_ANY_MOD,               "\033[B",        0,   -1},
	{ XKB_KEY_Down,         WL_ANY_MOD,               "\033OB",        0,   +1},
	{ XKB_KEY_Left,         ShiftMask,                "\033[1;2D",     0,    0},
	{ XKB_KEY_Left,         Mod1Mask,                 "\033[1;3D",     0,    0},
	{ XKB_KEY_Left,         ControlMask,              "\033[1;5D",     0,    0},
	{ XKB_KEY_Left,         WL_ANY_MOD,               "\033[D",        0,   -1},
	{ XKB_KEY_Left,         WL_ANY_MOD,               "\033OD",        0,   +1},
	{ XKB_KEY_Right,        ShiftMask,                "\033[1;2C",     0,    0},
	{ XKB_KEY_Right,        Mod1Mask,                 "\033[1;3C",     0,    0},
	{ XKB_KEY_Right,        ControlMask,              "\033[1;5C",     0,    0},
	{ XKB_KEY_Right,        WL_ANY_MOD,               "\033[C",        0,   -1},
	{ XKB_KEY_Right,        WL_ANY_MOD,               "\033OC",        0,   +1},
	{ XKB_KEY_ISO_Left_Tab, ShiftMask,                "\033[Z",        0,    0},
	{ XKB_KEY_Return,       Mod1Mask,                 "\033\r",        0,    0},
	{ XKB_KEY_Return,       WL_ANY_MOD,               "\r",            0,    0},
	{ XKB_KEY_Insert,       ShiftMask,                "\033[4l",      -1,    0},
	{ XKB_KEY_Insert,       ShiftMask,                "\033[2;2~",    +1,    0},
	{ XKB_KEY_Insert,       ControlMask,              "\033[L",       -1,    0},
	{ XKB_KEY_Insert,       ControlMask,              "\033[2;5~",    +1,    0},
	{ XKB_KEY_Insert,       WL_ANY_MOD,               "\033[4h",      -1,    0},
	{ XKB_KEY_Insert,       WL_ANY_MOD,               "\033[2~",      +1,    0},
	{ XKB_KEY_Delete,       ControlMask,              "\033[M",       -1,    0},
	{ XKB_KEY_Delete,       ControlMask,              "\033[3;5~",    +1,    0},
	{ XKB_KEY_Delete,       ShiftMask,                "\033[2K",      -1,    0},
	{ XKB_KEY_Delete,       ShiftMask,                "\033[3;2~",    +1,    0},
	{ XKB_KEY_Delete,       WL_ANY_MOD,               "\033[P",       -1,    0},
	{ XKB_KEY_Delete,       WL_ANY_MOD,               "\033[3~",      +1,    0},
	{ XKB_KEY_BackSpace,    WL_NO_MOD,                "\177",          0,    0},
	{ XKB_KEY_BackSpace,    Mod1Mask,                 "\033\177",      0,    0},
	{ XKB_KEY_Home,         ShiftMask,                "\033[2J",       0,   -1},
	{ XKB_KEY_Home,         ShiftMask,                "\033[1;2H",     0,   +1},
	{ XKB_KEY_Home,         WL_ANY_MOD,               "\033[H",        0,   -1},
	{ XKB_KEY_Home,         WL_ANY_MOD,               "\033[1~",       0,   +1},
	{ XKB_KEY_End,          ControlMask,              "\033[J",       -1,    0},
	{ XKB_KEY_End,          ControlMask,              "\033[1;5F",    +1,    0},
	{ XKB_KEY_End,          ShiftMask,                "\033[K",       -1,    0},
	{ XKB_KEY_End,          ShiftMask,                "\033[1;2F",    +1,    0},
	{ XKB_KEY_End,          WL_ANY_MOD,               "\033[4~",       0,    0},
	{ XKB_KEY_Prior,        ControlMask,              "\033[5;5~",     0,    0},
	{ XKB_KEY_Prior,        ShiftMask,                "\033[5;2~",     0,    0},
	{ XKB_KEY_Prior,        WL_ANY_MOD,               "\033[5~",       0,    0},
	{ XKB_KEY_Next,         ControlMask,              "\033[6;5~",     0,    0},
	{ XKB_KEY_Next,         ShiftMask,                "\033[6;2~",     0,    0},
	{ XKB_KEY_Next,         WL_ANY_MOD,               "\033[6~",       0,    0},
	{ XKB_KEY_F1,           WL_NO_MOD,                "\033OP",        0,    0},
	{ XKB_KEY_F2,           WL_NO_MOD,                "\033OQ",        0,    0},
	{ XKB_KEY_F3,           WL_NO_MOD,                "\033OR",        0,    0},
	{ XKB_KEY_F4,           WL_NO_MOD,                "\033OS",        0,    0},
	{ XKB_KEY_F5,           WL_NO_MOD,                "\033[15~",      0,    0},
	{ XKB_KEY_F6,           WL_NO_MOD,                "\033[17~",      0,    0},
	{ XKB_KEY_F7,           WL_NO_MOD,                "\033[18~",      0,    0},
	{ XKB_KEY_F8,           WL_NO_MOD,                "\033[19~",      0,    0},
	{ XKB_KEY_F9,           WL_NO_MOD,                "\033[20~",      0,    0},
	{ XKB_KEY_F10,          WL_NO_MOD,                "\033[21~",      0,    0},
	{ XKB_KEY_F11,          WL_NO_MOD,                "\033[23~",      0,    0},
	{ XKB_KEY_F12,          WL_NO_MOD,                "\033[24~",      0,    0},
};

static uint selmasks[] = {
	[SEL_RECTANGULAR] = Mod1Mask,
};

static char ascii_printable[] =
" !\"#$%&'()*+,-./0123456789:;<=>?"
"@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_"
"`abcdefghijklmnopqrstuvwxyz{|}~";
