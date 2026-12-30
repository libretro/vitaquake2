/*
   Copyright (C) 2017 Felipe Izzo
   Copyright (C) 1997-2001 Id Software, Inc.

   This program is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public License
   as published by the Free Software Foundation; either version 2
   of the License, or (at your option) any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

   See the GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; if not, write to the Free Software
   Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

 */

#include <ctype.h>
#include <libretro.h>
#include <libretro_file.h>
#include <retro_dirent.h>
#include <string/stdstring.h>
#include <array/rhmap.h>

#include <libretro_core_options.h>

#include "../client/client.h"
#include "../client/qmenu.h"
#include "../client/cdaudio.h"
#include "../client/snd_loc.h"
#include "../qcommon/savestate.h"
#include "disc.h"
#include "libretro_link.h"

#ifdef HAVE_REF_GL
#include "../ref_gl/gl_local.h"
#endif

#ifdef HAVE_RHI
#include "../ref_gl/rhi/rhi.h"
#endif

static bool first_boot = true;
#ifdef HAVE_REF_GL
static qboolean gl_set = false;
#endif
bool is_soft_render = false;
/* Software renderer: composite a truecolor RGB565 sky over the paletted
 * frame when env/<sky><suffix>.tga skies are present. Toggled by the
 * vitaquakeii_sw_truecolor_sky core option. */
int sw_truecolor_sky_enabled = 1;
/* Toggled by the vitaquakeii_sw_colored_lighting core option. */
int sw_colored_lighting_enabled = 1;

unsigned	sys_frame_time;
int rumble_tick;
void *tex_buffer = NULL;

/* Software-renderer present target. When the frontend offers a software
 * framebuffer and supports frame duplication, SWimp_EndFrame converts the
 * paletted frame straight into sw_present_target (honouring sw_present_pitch
 * in bytes), removing the tex_buffer -> frontend memcpy. sw_present_active
 * records whether the renderer actually produced a frame this call. */
void    *sw_present_target = NULL;
unsigned sw_present_pitch  = 0;
int      sw_present_active = 0;
static bool libretro_can_dupe = false;
static bool sw_have_presented = false;

bool cdaudio_enabled = true;

float libretro_hud_scale = 0.5f;
#ifdef HAVE_REF_GL
extern cvar_t *gl_shadows;
#ifdef HAVE_OPENGL
static bool libretro_shared_context = false;
#endif
/* A hardware renderer (ref_gl) draws, on OpenGL or through hw_backend */
static bool enable_opengl = true;
float libretro_gl_modulate = 2.0f;
/* The vitaquakeii_renderer option as read at startup */
static char renderer_option[16] = "auto";
#ifdef HAVE_RHI
/* ref_gl on Vulkan, Direct3D, deko3d or Metal (ref_gl/rhi); NULL while it draws with
 * OpenGL itself, or the software renderer does */
static const rhi_backend_t *hw_backend = NULL;
static struct retro_hw_render_callback rhi_hw_render;
#endif
#else
static const bool enable_opengl = false;
#endif
extern cvar_t *sw_texfilt;

refimport_t ri;

extern void M_PopMenu( void );
extern void M_ForceMenuOff( void );
extern int m_menudepth;

/* TODO/FIXME - should become float for better accuracy */
int      framerate    = 60;

/* Output sample rate actually in force this session, resolved from the
 * "Sound Samplerate (Hint)" core option (see update_audio_samplerate).
 * Drives info.timing.sample_rate, dma.speed, s_khz, the per-frame sample
 * count and the OGG music resampler. Defaults to the historical fixed rate. */
int      audio_sample_rate = AUDIO_SAMPLE_RATE;

float *gVertexBuffer;
float *gColorBuffer;
float *gTexCoordBuffer;

#ifdef HAVE_REF_GL
void ( APIENTRY * qglBlendFunc )(GLenum sfactor, GLenum dfactor);
void ( APIENTRY * qglTexImage2D )(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const GLvoid *pixels);
void ( APIENTRY * qglTexParameteri )(GLenum target, GLenum pname, GLint param);
void ( APIENTRY * qglBindFramebuffer )(GLenum target, GLuint framebuffer);
void ( APIENTRY * qglGenerateMipmap )(GLenum target);
void ( APIENTRY * qglTexSubImage2D )(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const GLvoid *pixels);
void ( APIENTRY * qglDepthMask )(GLboolean flag);
void ( APIENTRY * qglPushMatrix )(void);
void ( APIENTRY * qglRotatef )(GLfloat angle, GLfloat x, GLfloat y, GLfloat z);
void ( APIENTRY * qglTranslatef )(GLfloat x, GLfloat y, GLfloat z);
void ( APIENTRY * qglDepthRange )(GLclampd zNear, GLclampd zFar);
void ( APIENTRY * qglClear )(GLbitfield mask);
void ( APIENTRY * qglEnable )(GLenum cap);
void ( APIENTRY * qglDisable )(GLenum cap);
void ( APIENTRY * qglPopMatrix )(void);
void ( APIENTRY * qglGetFloatv )(GLenum pname, GLfloat *params);
void ( APIENTRY * qglOrtho )(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar);
void ( APIENTRY * qglFrustum )(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar);
void ( APIENTRY * qglLoadMatrixf )(const GLfloat *m);
void ( APIENTRY * qglLoadIdentity )(void);
void ( APIENTRY * qglMatrixMode )(GLenum mode);
void ( APIENTRY * qglBindTexture )(GLenum target, GLuint texture);
void ( APIENTRY * qglReadPixels )(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, GLvoid *pixels);
void ( APIENTRY * qglPolygonMode )(GLenum face, GLenum mode);
void ( APIENTRY * qglVertexPointer )(GLint size, GLenum type, GLsizei stride, const GLvoid *pointer);
void ( APIENTRY * qglColorPointer )(GLint size, GLenum type, GLsizei stride, const GLvoid *pointer);
void ( APIENTRY * qglTexCoordPointer )(GLint size, GLenum type, GLsizei stride, const GLvoid *pointer);
void ( APIENTRY * qglDrawElements )(GLenum mode, GLsizei count, GLenum type, const GLvoid *indices);
void ( APIENTRY * qglClearColor )(GLclampf red, GLclampf green, GLclampf blue, GLclampf alpha);
void ( APIENTRY * qglCullFace )(GLenum mode);
void ( APIENTRY * qglViewport )(GLint x, GLint y, GLsizei width, GLsizei height);
void ( APIENTRY * qglDeleteTextures )(GLsizei n, const GLuint *textures);
void ( APIENTRY * qglClearStencil )(GLint s);
void ( APIENTRY * qglColor4f )(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha);
void ( APIENTRY * qglScissor )(GLint x, GLint y, GLsizei width, GLsizei height);
void ( APIENTRY * qglEnableClientState )(GLenum array);
void ( APIENTRY * qglDisableClientState )(GLenum array);
void ( APIENTRY * qglStencilFunc )(GLenum func, GLint ref, GLuint mask);
void ( APIENTRY * qglStencilOp )(GLenum fail, GLenum zfail, GLenum zpass);
void ( APIENTRY * qglScalef )(GLfloat x, GLfloat y, GLfloat z);
void ( APIENTRY * qglDepthFunc )(GLenum func);
void ( APIENTRY * qglTexEnvi )(GLenum target, GLenum pname, GLint param);
void ( APIENTRY * qglAlphaFunc )(GLenum func,  GLclampf ref);

#define GL_FUNCS_NUM 44

typedef struct api_entry{
   void *ptr;
} api_entry;

api_entry funcs[GL_FUNCS_NUM];
#endif

char g_rom_dir[1024] = {0};
char g_save_dir[1024] = {0};
char g_music_dir[1024] = {0};

#ifdef HAVE_OPENGL
/* The frontend's OpenGL context.  ref_gl draws through the qgl table;
 * the few calls below are the rest of what the core makes: they put
 * aside what a frontend's own drawing leaves bound, which fixed-function
 * drawing would trip over, and put its defaults back afterwards. */
static struct retro_hw_render_callback hw_render;

#define CORE_GL_ARRAY_BUFFER                     0x8892
#define CORE_GL_FRAMEBUFFER                      0x8D40
#define CORE_GL_TEXTURE0                         0x84C0
#define CORE_GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS 0x8B4D
#define CORE_GL_CCW                              0x0901
#define CORE_GL_MAX_ATTRIB                       8

static void (APIENTRY *core_glBindBuffer)(GLenum target, GLuint buffer);
static void (APIENTRY *core_glDisableVertexAttribArray)(GLuint index);
static void (APIENTRY *core_glUseProgram)(GLuint program);
static void (APIENTRY *core_glActiveTexture)(GLenum texture);
static void (APIENTRY *core_glGetIntegerv)(GLenum pname, GLint *data);
static void (APIENTRY *core_glStencilMask)(GLuint mask);
static void (APIENTRY *core_glFrontFace)(GLenum mode);
static GLint core_gl_texture_units;
#endif

#ifdef HAVE_REF_GL
#define MAX_INDICES 4096
uint16_t* indices = NULL;

float *gVertexBufferPtr = NULL;
float *gColorBufferPtr = NULL;
float *gTexCoordBufferPtr = NULL;
#endif

static retro_log_printf_t log_cb;
static retro_video_refresh_t video_cb;
static retro_audio_sample_t audio_cb;
static retro_audio_sample_batch_t audio_batch_cb;
/* Float audio output, negotiated once in retro_load_game via
 * RETRO_ENVIRONMENT_GET_AUDIO_SAMPLE_BATCH_FLOAT. use_float_output stays 0
 * (and audio_batch_cb_float NULL) on any frontend that doesn't support it,
 * which keeps the deterministic int16 path. */
static retro_audio_sample_batch_float_t audio_batch_cb_float = NULL;
static int use_float_output = 0;
retro_environment_t environ_cb;
static retro_input_poll_t poll_cb;
static retro_input_state_t input_cb;
static struct retro_rumble_interface rumble;
static bool libretro_supports_bitmasks = false;

/* Tri-state: unknown until first frame, then latched */
enum sw_fb_state { SW_FB_UNKNOWN, SW_FB_SUPPORTED, SW_FB_UNSUPPORTED };
static enum sw_fb_state sw_fb_status = SW_FB_UNKNOWN;

static void audio_callback(void);
static unsigned audio_frames_carry;
static unsigned frame_ms_carry;

static unsigned ahead_frames;   /* the frontend runs ahead, as of so many ago */
static bool     options_again;  /* the options are to be read as if changed */

static void RETRO_CALLCONV state_release(const void *data, size_t size)
{
   (void)data;
   (void)size;
}

static unsigned quake_input_device = RETRO_DEVICE_JOYPAD;

/* System analog stick range is -0x8000 to 0x8000 */
#define ANALOG_RANGE 0x8000
/* Default deadzone: 15% */
static int analog_deadzone = (int)(0.15f * ANALOG_RANGE);

typedef struct {
   char *keyname;
   int keynum;
   char *command;
} input_bind_t;

static struct retro_input_descriptor input_desc[] = {
   { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT,   "Open Inventory" },
   { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP,     "Menu Up" },
   { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN,   "Menu Down" },
   { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT,  "Use Inventory Item" },
   { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B,      "Menu Cancel" },
   { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A,      "Menu Select" },
   { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_X,      "Second Fire (Soldier of Fortune)" },
   { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_Y,      "Next Weapon" },
   { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L,      "Run" },
   { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R,      "Crouch / Descend" },
   { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2,     "Jump / Climb" },
   { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2,     "Attack" },
   { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R3,     "Drop Inventory Item" },
   { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "Show / Hide Help Computer" },
   { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START,  "Show Menu" },
   { 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT,  RETRO_DEVICE_ID_ANALOG_X, "Strafe" },
   { 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT,  RETRO_DEVICE_ID_ANALOG_Y, "Move" },
   { 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X, "Horizontal Turn" },
   { 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y, "Vertical Look" },
   { 0 },
};

/* Note: K_AUX1 and K_AUX4 are reserved for use
 * in the menu - but we still have to bind them
 * to *something*, otherwise the keys will be
 * ignored (great design there...) */
static const input_bind_t input_binds_pad[] = {
   [RETRO_DEVICE_ID_JOYPAD_B]      = { "AUX4",       K_AUX4,       "" }, /* Menu Cancel */
   [RETRO_DEVICE_ID_JOYPAD_Y]      = { "AUX2",       K_AUX2,       "weapnext" },
   [RETRO_DEVICE_ID_JOYPAD_SELECT] = { "SELECT",     K_ENTER,      "help" },
   [RETRO_DEVICE_ID_JOYPAD_START]  = { "START",      K_ESCAPE,     "" }, /* Menu Show */
   [RETRO_DEVICE_ID_JOYPAD_UP]     = { "UPARROW",    K_UPARROW,    "invprev" },
   [RETRO_DEVICE_ID_JOYPAD_DOWN]   = { "DOWNARROW",  K_DOWNARROW,  "invnext" },
   [RETRO_DEVICE_ID_JOYPAD_LEFT]   = { "LEFTARROW",  K_LEFTARROW,  "inven" },
   [RETRO_DEVICE_ID_JOYPAD_RIGHT]  = { "RIGHTARROW", K_RIGHTARROW, "invuse" },
   [RETRO_DEVICE_ID_JOYPAD_A]      = { "AUX1",       K_AUX1,       "" }, /* Menu Select */
   [RETRO_DEVICE_ID_JOYPAD_X]      = { "AUX9",       K_AUX9,       "" }, /* (Soldier of Fortune) Second Fire */
   [RETRO_DEVICE_ID_JOYPAD_L]      = { "AUX3",       K_AUX3,       "+speed" },
   [RETRO_DEVICE_ID_JOYPAD_R]      = { "AUX5",       K_AUX5,       "+movedown" },
   [RETRO_DEVICE_ID_JOYPAD_L2]     = { "AUX6",       K_AUX6,       "+moveup" },
   [RETRO_DEVICE_ID_JOYPAD_R2]     = { "AUX7",       K_AUX7,       "+attack" },
   [RETRO_DEVICE_ID_JOYPAD_L3]     = { 0 },
   [RETRO_DEVICE_ID_JOYPAD_R3]     = { "AUX8",       K_AUX8,       "invdrop" },
};
#define INPUT_BINDS_PAD_LEN (sizeof(input_binds_pad) / sizeof(input_binds_pad[0]))

enum input_kb_key_type
{
   KB_KEY_UP = 0,
   KB_KEY_DOWN,
   KB_KEY_LEFT,
   KB_KEY_RIGHT,
   KB_KEY_MENU_SHOW,
   KB_KEY_MENU_SELECT,
   KB_KEY_MENU_CANCEL,
   KB_KEY_HELP,
   KB_KEY_INVENTORY_SHOW,
   KB_KEY_INVENTORY_PREV,
   KB_KEY_INVENTORY_NEXT,
   KB_KEY_INVENTORY_USE,
   KB_KEY_INVENTORY_DROP,
   KB_KEY_WEAPON_NEXT,
   KB_KEY_RUN,
   KB_KEY_JUMP,
   KB_KEY_CROUCH,
   KB_KEY_LAST
};

static unsigned input_kb_map[KB_KEY_LAST] = {0};

typedef struct {
   char *key;
   enum input_kb_key_type type;
   unsigned default_id;
} input_kb_map_option_t;

static const input_kb_map_option_t input_kb_map_options[] = {
   { "vitaquakeii_kb_map_up",             KB_KEY_UP,             RETROK_w },
   { "vitaquakeii_kb_map_down",           KB_KEY_DOWN,           RETROK_s },
   { "vitaquakeii_kb_map_left",           KB_KEY_LEFT,           RETROK_a },
   { "vitaquakeii_kb_map_right",          KB_KEY_RIGHT,          RETROK_d },
   { "vitaquakeii_kb_map_menu_show",      KB_KEY_MENU_SHOW,      RETROK_ESCAPE },
   { "vitaquakeii_kb_map_menu_select",    KB_KEY_MENU_SELECT,    RETROK_RETURN },
   { "vitaquakeii_kb_map_menu_cancel",    KB_KEY_MENU_CANCEL,    RETROK_BACKSPACE },
   { "vitaquakeii_kb_map_menu_help",      KB_KEY_HELP,           RETROK_F1 },
   { "vitaquakeii_kb_map_inventory_show", KB_KEY_INVENTORY_SHOW, RETROK_TAB },
   { "vitaquakeii_kb_map_inventory_prev", KB_KEY_INVENTORY_PREV, RETROK_q },
   { "vitaquakeii_kb_map_inventory_next", KB_KEY_INVENTORY_NEXT, RETROK_e },
   { "vitaquakeii_kb_map_inventory_use",  KB_KEY_INVENTORY_USE,  RETROK_r },
   { "vitaquakeii_kb_map_inventory_drop", KB_KEY_INVENTORY_DROP, RETROK_v },
   { "vitaquakeii_kb_map_weapon_next",    KB_KEY_WEAPON_NEXT,    RETROK_f },
   { "vitaquakeii_kb_map_run",            KB_KEY_RUN,            RETROK_LSHIFT },
   { "vitaquakeii_kb_map_jump",           KB_KEY_JUMP,           RETROK_SPACE },
   { "vitaquakeii_kb_map_crouch",         KB_KEY_CROUCH,         RETROK_LCTRL },
};
#define INPUT_KB_MAP_OPTIONS_LEN (sizeof(input_kb_map_options) / sizeof(input_kb_map_options[0]))

typedef struct {
   unsigned id;
   char *id_str;
   char *name;
} input_kb_key_t;

#define INPUT_KB_KEYS_ENTRY(id, name) { id, #id, name }

static const input_kb_key_t input_kb_keys[] = {
   INPUT_KB_KEYS_ENTRY(RETROK_BACKSPACE,    "Backspace"),
   INPUT_KB_KEYS_ENTRY(RETROK_TAB,          "Tab"),
   INPUT_KB_KEYS_ENTRY(RETROK_CLEAR,        "Clear"),
   INPUT_KB_KEYS_ENTRY(RETROK_RETURN,       "Return"),
   INPUT_KB_KEYS_ENTRY(RETROK_PAUSE,        "Pause"),
   INPUT_KB_KEYS_ENTRY(RETROK_ESCAPE,       "Esc"),
   INPUT_KB_KEYS_ENTRY(RETROK_SPACE,        "Space"),
   INPUT_KB_KEYS_ENTRY(RETROK_HASH,         "#"),
   INPUT_KB_KEYS_ENTRY(RETROK_QUOTE,        "'"),
   INPUT_KB_KEYS_ENTRY(RETROK_COMMA,        ","),
   INPUT_KB_KEYS_ENTRY(RETROK_MINUS,        "-"),
   INPUT_KB_KEYS_ENTRY(RETROK_PERIOD,       "."),
   INPUT_KB_KEYS_ENTRY(RETROK_SLASH,        "/"),
   INPUT_KB_KEYS_ENTRY(RETROK_0,            "0"),
   INPUT_KB_KEYS_ENTRY(RETROK_1,            "1"),
   INPUT_KB_KEYS_ENTRY(RETROK_2,            "2"),
   INPUT_KB_KEYS_ENTRY(RETROK_3,            "3"),
   INPUT_KB_KEYS_ENTRY(RETROK_4,            "4"),
   INPUT_KB_KEYS_ENTRY(RETROK_5,            "5"),
   INPUT_KB_KEYS_ENTRY(RETROK_6,            "6"),
   INPUT_KB_KEYS_ENTRY(RETROK_7,            "7"),
   INPUT_KB_KEYS_ENTRY(RETROK_8,            "8"),
   INPUT_KB_KEYS_ENTRY(RETROK_9,            "9"),
   INPUT_KB_KEYS_ENTRY(RETROK_SEMICOLON,    ";"),
   INPUT_KB_KEYS_ENTRY(RETROK_LESS,         "<"),
   INPUT_KB_KEYS_ENTRY(RETROK_EQUALS,       "="),
   INPUT_KB_KEYS_ENTRY(RETROK_GREATER,      ">"),
   INPUT_KB_KEYS_ENTRY(RETROK_LEFTBRACKET,  "["),
   INPUT_KB_KEYS_ENTRY(RETROK_BACKSLASH,    "\\"),
   INPUT_KB_KEYS_ENTRY(RETROK_RIGHTBRACKET, "]"),
   INPUT_KB_KEYS_ENTRY(RETROK_BACKQUOTE,    "`"),
   INPUT_KB_KEYS_ENTRY(RETROK_a,            "a"),
   INPUT_KB_KEYS_ENTRY(RETROK_b,            "b"),
   INPUT_KB_KEYS_ENTRY(RETROK_c,            "c"),
   INPUT_KB_KEYS_ENTRY(RETROK_d,            "d"),
   INPUT_KB_KEYS_ENTRY(RETROK_e,            "e"),
   INPUT_KB_KEYS_ENTRY(RETROK_f,            "f"),
   INPUT_KB_KEYS_ENTRY(RETROK_g,            "g"),
   INPUT_KB_KEYS_ENTRY(RETROK_h,            "h"),
   INPUT_KB_KEYS_ENTRY(RETROK_i,            "i"),
   INPUT_KB_KEYS_ENTRY(RETROK_j,            "j"),
   INPUT_KB_KEYS_ENTRY(RETROK_k,            "k"),
   INPUT_KB_KEYS_ENTRY(RETROK_l,            "l"),
   INPUT_KB_KEYS_ENTRY(RETROK_m,            "m"),
   INPUT_KB_KEYS_ENTRY(RETROK_n,            "n"),
   INPUT_KB_KEYS_ENTRY(RETROK_o,            "o"),
   INPUT_KB_KEYS_ENTRY(RETROK_p,            "p"),
   INPUT_KB_KEYS_ENTRY(RETROK_q,            "q"),
   INPUT_KB_KEYS_ENTRY(RETROK_r,            "r"),
   INPUT_KB_KEYS_ENTRY(RETROK_s,            "s"),
   INPUT_KB_KEYS_ENTRY(RETROK_t,            "t"),
   INPUT_KB_KEYS_ENTRY(RETROK_u,            "u"),
   INPUT_KB_KEYS_ENTRY(RETROK_v,            "v"),
   INPUT_KB_KEYS_ENTRY(RETROK_w,            "w"),
   INPUT_KB_KEYS_ENTRY(RETROK_x,            "x"),
   INPUT_KB_KEYS_ENTRY(RETROK_y,            "y"),
   INPUT_KB_KEYS_ENTRY(RETROK_z,            "z"),
   INPUT_KB_KEYS_ENTRY(RETROK_DELETE,       "Delete"),
   INPUT_KB_KEYS_ENTRY(RETROK_KP0,          "Keypad 0"),
   INPUT_KB_KEYS_ENTRY(RETROK_KP1,          "Keypad 1"),
   INPUT_KB_KEYS_ENTRY(RETROK_KP2,          "Keypad 2"),
   INPUT_KB_KEYS_ENTRY(RETROK_KP3,          "Keypad 3"),
   INPUT_KB_KEYS_ENTRY(RETROK_KP4,          "Keypad 4"),
   INPUT_KB_KEYS_ENTRY(RETROK_KP5,          "Keypad 5"),
   INPUT_KB_KEYS_ENTRY(RETROK_KP6,          "Keypad 6"),
   INPUT_KB_KEYS_ENTRY(RETROK_KP7,          "Keypad 7"),
   INPUT_KB_KEYS_ENTRY(RETROK_KP8,          "Keypad 8"),
   INPUT_KB_KEYS_ENTRY(RETROK_KP9,          "Keypad 9"),
   INPUT_KB_KEYS_ENTRY(RETROK_KP_PERIOD,    "Keypad ."),
   INPUT_KB_KEYS_ENTRY(RETROK_KP_DIVIDE,    "Keypad /"),
   INPUT_KB_KEYS_ENTRY(RETROK_KP_MULTIPLY,  "Keypad *"),
   INPUT_KB_KEYS_ENTRY(RETROK_KP_MINUS,     "Keypad -"),
   INPUT_KB_KEYS_ENTRY(RETROK_KP_PLUS,      "Keypad +"),
   INPUT_KB_KEYS_ENTRY(RETROK_KP_ENTER,     "Keypad Enter"),
   INPUT_KB_KEYS_ENTRY(RETROK_KP_EQUALS,    "Keypad ="),
   INPUT_KB_KEYS_ENTRY(RETROK_UP,           "Cursor Up"),
   INPUT_KB_KEYS_ENTRY(RETROK_DOWN,         "Cursor Down"),
   INPUT_KB_KEYS_ENTRY(RETROK_RIGHT,        "Cursor Right"),
   INPUT_KB_KEYS_ENTRY(RETROK_LEFT,         "Cursor Left"),
   INPUT_KB_KEYS_ENTRY(RETROK_INSERT,       "Insert"),
   INPUT_KB_KEYS_ENTRY(RETROK_HOME,         "Home"),
   INPUT_KB_KEYS_ENTRY(RETROK_END,          "End"),
   INPUT_KB_KEYS_ENTRY(RETROK_PAGEUP,       "PgUp"),
   INPUT_KB_KEYS_ENTRY(RETROK_PAGEDOWN,     "PgDn"),
   INPUT_KB_KEYS_ENTRY(RETROK_F1,           "F1"),
   INPUT_KB_KEYS_ENTRY(RETROK_F2,           "F2"),
   INPUT_KB_KEYS_ENTRY(RETROK_F3,           "F3"),
   INPUT_KB_KEYS_ENTRY(RETROK_F4,           "F4"),
   INPUT_KB_KEYS_ENTRY(RETROK_F5,           "F5"),
   INPUT_KB_KEYS_ENTRY(RETROK_F6,           "F6"),
   INPUT_KB_KEYS_ENTRY(RETROK_F7,           "F7"),
   INPUT_KB_KEYS_ENTRY(RETROK_F8,           "F8"),
   INPUT_KB_KEYS_ENTRY(RETROK_F9,           "F9"),
   INPUT_KB_KEYS_ENTRY(RETROK_F10,          "F10"),
   INPUT_KB_KEYS_ENTRY(RETROK_F11,          "F11"),
   INPUT_KB_KEYS_ENTRY(RETROK_F12,          "F12"),
   INPUT_KB_KEYS_ENTRY(RETROK_F13,          "F13"),
   INPUT_KB_KEYS_ENTRY(RETROK_F14,          "F14"),
   INPUT_KB_KEYS_ENTRY(RETROK_F15,          "F15"),
   INPUT_KB_KEYS_ENTRY(RETROK_NUMLOCK,      "Num Lock"),
   INPUT_KB_KEYS_ENTRY(RETROK_CAPSLOCK,     "Caps Lock"),
   INPUT_KB_KEYS_ENTRY(RETROK_SCROLLOCK,    "Scroll Lock"),
   INPUT_KB_KEYS_ENTRY(RETROK_LSHIFT,       "Left Shift"),
   INPUT_KB_KEYS_ENTRY(RETROK_RSHIFT,       "Right Shift"),
   INPUT_KB_KEYS_ENTRY(RETROK_LCTRL,        "Left Ctrl"),
   INPUT_KB_KEYS_ENTRY(RETROK_RCTRL,        "Right Ctrl"),
   INPUT_KB_KEYS_ENTRY(RETROK_LALT,         "Left Alt"),
   INPUT_KB_KEYS_ENTRY(RETROK_RALT,         "Right Alt"),
   INPUT_KB_KEYS_ENTRY(RETROK_LMETA,        "Left Meta"),
   INPUT_KB_KEYS_ENTRY(RETROK_RMETA,        "Right Meta"),
   INPUT_KB_KEYS_ENTRY(RETROK_LSUPER,       "Left Super"),
   INPUT_KB_KEYS_ENTRY(RETROK_RSUPER,       "Right Super"),
};
#define INPUT_KB_KEYS_LEN (sizeof(input_kb_keys) / sizeof(input_kb_keys[0]))

static const input_kb_key_t **input_kb_keys_hash_map = NULL;

/* The game's own keys, as its default.cfg has them (less the keys of
 * looking up and down, which the mouse does), with the mouse's buttons
 * and wheel */
static const struct { const char *keyname; const char *command; } input_defaults_kb[] = {
   { "1", "use Blaster" },          { "2", "use Shotgun" },
   { "3", "use Super Shotgun" },    { "4", "use Machinegun" },
   { "5", "use Chaingun" },         { "6", "use Grenade Launcher" },
   { "7", "use Rocket Launcher" },  { "8", "use HyperBlaster" },
   { "9", "use Railgun" },          { "0", "use BFG10K" },
   { "g", "use grenades" },         { "b", "use rebreather" },
   { "i", "use invulnerability" },  { "p", "use power shield" },
   { "h", "wave 0" },               { "j", "wave 1" },
   { "k", "wave 2" },               { "l", "wave 3" },
   { "u", "wave 4" },
   { "UPARROW", "+forward" },       { "DOWNARROW", "+back" },
   { "LEFTARROW", "+left" },        { "RIGHTARROW", "+right" },
   { "ALT", "+strafe" },            { ",", "+moveleft" },
   { ".", "+moveright" },           { "c", "+movedown" },
   { "CTRL", "+attack" },           { "SHIFT", "+speed" },
   { "SPACE", "+moveup" },          { "END", "centerview" },
   { "TAB", "inven" },              { "ENTER", "invuse" },
   { "[", "invprev" },              { "]", "invnext" },
   { "BACKSPACE", "invdrop" },      { "/", "weapnext" },
   { "PAUSE", "pause" },            { "t", "messagemode" },
   { "F1", "cmd help" },            { "F2", "menu_savegame" },
   { "F3", "menu_loadgame" },       { "F4", "menu_keys" },
   { "F6", "save quick" },          { "F9", "load quick" },
   { "=", "sizeup" },               { "-", "sizedown" },
   { "MOUSE1", "+attack" },         { "MOUSE2", "+moveup" },
   { "MOUSE3", "weapnext" },
   { "MWHEELUP", "weapprev" },      { "MWHEELDOWN", "weapnext" },
};
#define INPUT_DEFAULTS_KB_LEN (sizeof(input_defaults_kb) / sizeof(input_defaults_kb[0]))

static const input_bind_t input_binds_kb[] = {
   [KB_KEY_UP]             = { "UPARROW",    K_UPARROW,    "+forward" },
   [KB_KEY_DOWN]           = { "DOWNARROW",  K_DOWNARROW,  "+back" },
   [KB_KEY_LEFT]           = { "LEFTARROW",  K_LEFTARROW,  "+moveleft" },
   [KB_KEY_RIGHT]          = { "RIGHTARROW", K_RIGHTARROW, "+moveright" },
   [KB_KEY_MENU_SHOW]      = { "START",      K_ESCAPE,     "" },
   [KB_KEY_MENU_SELECT]    = { "AUX1",       K_AUX1,       "" },
   [KB_KEY_MENU_CANCEL]    = { "AUX4",       K_AUX4,       "" },
   [KB_KEY_HELP]           = { "SELECT",     K_ENTER,      "help" },
   [KB_KEY_INVENTORY_SHOW] = { "AUX2",       K_AUX2,       "inven" },
   [KB_KEY_INVENTORY_PREV] = { "AUX3",       K_AUX3,       "invprev" },
   [KB_KEY_INVENTORY_NEXT] = { "AUX5",       K_AUX5,       "invnext" },
   [KB_KEY_INVENTORY_USE]  = { "AUX6",       K_AUX6,       "invuse" },
   [KB_KEY_INVENTORY_DROP] = { "AUX7",       K_AUX7,       "invdrop" },
   [KB_KEY_WEAPON_NEXT]    = { "AUX8",       K_AUX8,       "weapnext" },
   [KB_KEY_RUN]            = { "AUX9",       K_AUX9,       "+speed" },
   [KB_KEY_JUMP]           = { "AUX10",      K_AUX10,      "+moveup" },
   [KB_KEY_CROUCH]         = { "AUX11",      K_AUX11,      "+movedown" },
};
#define INPUT_BINDS_KB_LEN (sizeof(input_binds_kb) / sizeof(input_binds_kb[0]))

static void initialise_kb_mapping_opts(void)
{
   size_t opt_idx;
   size_t opt_val_idx;

   /* Populate 'vitaquakeii_kb_map' entries
    * in libretro_core_options.h 'option_defs_us'
    * array */
   for (opt_idx = 0; opt_idx < INPUT_KB_MAP_OPTIONS_LEN; opt_idx++)
   {
      const char *key     = input_kb_map_options[opt_idx].key;
      unsigned default_id = input_kb_map_options[opt_idx].default_id;
      struct retro_core_option_v2_definition *opt_def;

      /* Find current option */
      for (opt_def = option_defs_us; opt_def->key; opt_def++)
      {
         if (!string_is_equal(opt_def->key, key))
            continue;

         /* We have a match
          * > Populate option values */
         for (opt_val_idx = 0; opt_val_idx < INPUT_KB_KEYS_LEN; opt_val_idx++)
         {
            opt_def->values[opt_val_idx].value = input_kb_keys[opt_val_idx].id_str;
            opt_def->values[opt_val_idx].label = input_kb_keys[opt_val_idx].name;

            /* Set default value */
            if (default_id == input_kb_keys[opt_val_idx].id)
               opt_def->default_value = input_kb_keys[opt_val_idx].id_str;
         }
         opt_def->values[INPUT_KB_KEYS_LEN].value = NULL;
         opt_def->values[INPUT_KB_KEYS_LEN].label = NULL;

         break;
      }
   }
}

static void update_kb_mapping(void)
{
   struct retro_variable var;
   size_t opt_idx;

   for (opt_idx = 0; opt_idx < INPUT_KB_MAP_OPTIONS_LEN; opt_idx++)
   {
      const char *key             = input_kb_map_options[opt_idx].key;
      enum input_kb_key_type type = input_kb_map_options[opt_idx].type;
      unsigned default_id         = input_kb_map_options[opt_idx].default_id;

      input_kb_map[type] = default_id;
      var.key            = key;
      var.value          = NULL;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         const input_kb_key_t *input_kb_key = RHMAP_GET_STR(input_kb_keys_hash_map, var.value);
         if (input_kb_key)
            input_kb_map[type] = input_kb_key->id;
      }
   }
}

static int kb_quake_key(unsigned id);
/* (of game_modules, below) */
#define GAME_MODULE_CTF      4
#define GAME_MODULE_HERETIC2 5
#define GAME_MODULE_SOF      6
static bool game_is(unsigned module);

static void set_input_binds(void)
{
   const input_bind_t *input_binds;
   size_t input_binds_len;
   char buf[100];
   size_t i;

   if (quake_input_device == RETRO_DEVICE_KEYBOARD)
   {
      /* The game's own keys (its default.cfg), and on top of them the
       * key of each action of the "Keyboard Mapping" options. As text for
       * the command buffer, like the pad's: what is bound is the last
       * word after the config files. (A key whose name the command line
       * would take apart - ; and " - is bound in place.) */
      Cbuf_AddText("unbindall\n");
      for (i = 0; i < INPUT_DEFAULTS_KB_LEN; i++)
      {
         snprintf(buf, sizeof(buf), "bind %s \"%s\"\n",
               input_defaults_kb[i].keyname, input_defaults_kb[i].command);
         Cbuf_AddText(buf);
      }
      for (i = 0; i < KB_KEY_LAST; i++)
      {
         const int key = kb_quake_key(input_kb_map[i]);
         if (!key || !input_binds_kb[i].command[0])
            continue;
         if (key == ';' || key == '"')
            continue;
         snprintf(buf, sizeof(buf), "bind %s \"%s\"\n",
               Key_KeynumToString(key), input_binds_kb[i].command);
         Cbuf_AddText(buf);
      }
      /* (Heretic II's buttons and levers are pushed, and Soldier of
       * Fortune's) */
      if (game_is(GAME_MODULE_HERETIC2) || game_is(GAME_MODULE_SOF))
         Cbuf_AddText("bind e \"+use\"\n");
      if (game_is(GAME_MODULE_SOF))
         Cbuf_AddText("bind MOUSE2 \"+altattack\"\nbind F1 \"menu objectives\"\nbind g \"use Grenade\"\nbind h \"use Medical kit\"\n"
               "bind ' \"+weaponextra1\"\nbind SEMICOLON \"+weaponextra2\"\nbind z \"+leanleft\"\nbind x \"+leanright\"\n");
      return;
   }

   input_binds     = input_binds_pad;
   input_binds_len = INPUT_BINDS_PAD_LEN;

   Cbuf_AddText("unbindall\n");

   for (i = 0; i < input_binds_len; i++)
   {
      if (!input_binds[i].keyname)
         continue;

      snprintf(buf, sizeof(buf),
            "bind %s \"%s\"\n",
            input_binds[i].keyname,
            input_binds[i].command);

      Cbuf_AddText(buf);
   }

   if (game_is(GAME_MODULE_HERETIC2) || game_is(GAME_MODULE_SOF))
      Cbuf_AddText("bind AUX1 \"+use\"\n");
   if (game_is(GAME_MODULE_SOF))
      Cbuf_AddText("bind AUX9 \"+altattack\"\nbind SELECT \"menu objectives\"\n"
            "bind UPARROW \"+extra1oritem\"\nbind DOWNARROW \"+extra2oritem\"\n");
}

static bool context_needs_reinit = true;

#ifdef HAVE_REF_GL
void GL_DrawPolygon(GLenum prim, int num)
{
   qglDrawElements(prim, num, GL_UNSIGNED_SHORT, indices);
}

void glVertexAttribPointerMapped(int id, void* ptr)
{
   switch (id)
   {
      case 0: /* Vertex */
         qglVertexPointer(3, GL_FLOAT, 0, ptr);
         break;
      case 1: /* TexCoord */
         qglTexCoordPointer(2, GL_FLOAT, 0, ptr);
         break;
      case 2: /* Color */
         qglColorPointer(4, GL_FLOAT, 0, ptr);
         break;
   }
}

#ifdef HAVE_OPENGL
/* ref_gl draws what has no texture with the coordinate array off, as the
 * GL it was ported to took it; fixed-function OpenGL samples the bound
 * texture regardless, so texturing follows the array here. */
static void (APIENTRY *core_glEnable)(GLenum);
static void (APIENTRY *core_glDisable)(GLenum);
static void (APIENTRY *core_glEnableClientState)(GLenum);
static void (APIENTRY *core_glDisableClientState)(GLenum);

static void APIENTRY core_client_state_on(GLenum array)
{
   core_glEnableClientState(array);
   if (array == GL_TEXTURE_COORD_ARRAY)
      core_glEnable(GL_TEXTURE_2D);
}

static void APIENTRY core_client_state_off(GLenum array)
{
   core_glDisableClientState(array);
   if (array == GL_TEXTURE_COORD_ARRAY)
      core_glDisable(GL_TEXTURE_2D);
}

static bool initialize_gl()
{
   funcs[0].ptr  = qglTexImage2D         = (void (*)(GLenum,  GLint,  GLint,  GLsizei,  GLsizei,  GLint,  GLenum,  GLenum,  const GLvoid *))hw_render.get_proc_address ("glTexImage2D");
   funcs[1].ptr  = qglTexSubImage2D      = (void (*)(GLenum,  GLint,  GLint,  GLint,  GLsizei,  GLsizei,  GLenum,  GLenum,  const GLvoid *))hw_render.get_proc_address ("glTexSubImage2D");
   funcs[2].ptr  = qglTexParameteri      = (void (*)(GLenum,  GLenum,  GLint))hw_render.get_proc_address ("glTexParameteri");
   funcs[3].ptr  = qglBindFramebuffer    = (void (*)(GLenum,  GLuint))hw_render.get_proc_address ("glBindFramebuffer");
   funcs[4].ptr  = qglGenerateMipmap     = (void (*)(GLenum))hw_render.get_proc_address ("glGenerateMipmap");
   funcs[5].ptr  = qglBlendFunc          = (void (*)(GLenum,  GLenum))hw_render.get_proc_address ("glBlendFunc");
   funcs[6].ptr  = qglTexSubImage2D      = (void (*)(GLenum,  GLint,  GLint,  GLint,  GLsizei,  GLsizei,  GLenum,  GLenum,  const GLvoid *))hw_render.get_proc_address ("glTexSubImage2D");
   funcs[7].ptr  = qglDepthMask          = (void (*)(GLboolean))hw_render.get_proc_address ("glDepthMask");
   funcs[8].ptr  = qglPushMatrix         = hw_render.get_proc_address ("glPushMatrix");
   funcs[9].ptr  = qglRotatef            = (void (*)(GLfloat,  GLfloat,  GLfloat,  GLfloat))hw_render.get_proc_address ("glRotatef");
   funcs[10].ptr = qglTranslatef         = (void (*)(GLfloat,  GLfloat,  GLfloat))hw_render.get_proc_address ("glTranslatef");
   funcs[11].ptr = qglDepthRange         = (void (*)(GLdouble,  GLdouble))hw_render.get_proc_address ("glDepthRange");
   funcs[12].ptr = qglClear              = (void (*)(GLbitfield))hw_render.get_proc_address ("glClear");
   funcs[13].ptr = qglCullFace           = (void (*)(GLenum))hw_render.get_proc_address ("glCullFace");
   funcs[14].ptr = qglClearColor         = (void (*)(GLfloat,  GLfloat,  GLfloat,  GLfloat))hw_render.get_proc_address ("glClearColor");
   funcs[15].ptr = qglEnable             = (void (*)(GLenum))hw_render.get_proc_address ("glEnable");
   funcs[16].ptr = qglDisable            = (void (*)(GLenum))hw_render.get_proc_address ("glDisable");
   funcs[17].ptr = qglEnableClientState  = (void (*)(GLenum))hw_render.get_proc_address ("glEnableClientState");
   funcs[18].ptr = qglDisableClientState = (void (*)(GLenum))hw_render.get_proc_address ("glDisableClientState");
   funcs[19].ptr = qglPopMatrix          = hw_render.get_proc_address ("glPopMatrix");
   funcs[20].ptr = qglGetFloatv          = (void (*)(GLenum,  GLfloat *))hw_render.get_proc_address ("glGetFloatv");
   funcs[21].ptr = qglOrtho              = (void (*)(GLdouble,  GLdouble,  GLdouble,  GLdouble,  GLdouble,  GLdouble))hw_render.get_proc_address ("glOrtho");
   funcs[22].ptr = qglFrustum            = (void (*)(GLdouble,  GLdouble,  GLdouble,  GLdouble,  GLdouble,  GLdouble))hw_render.get_proc_address ("glFrustum");
   funcs[23].ptr = qglLoadMatrixf        = (void (*)(const GLfloat *))hw_render.get_proc_address ("glLoadMatrixf");
   funcs[24].ptr = qglLoadIdentity       = hw_render.get_proc_address ("glLoadIdentity");
   funcs[25].ptr = qglMatrixMode         = (void (*)(GLenum))hw_render.get_proc_address ("glMatrixMode");
   funcs[26].ptr = qglBindTexture        = (void (*)(GLenum,  GLuint))hw_render.get_proc_address ("glBindTexture");
   funcs[27].ptr = qglReadPixels         = (void (*)(GLint,  GLint,  GLsizei,  GLsizei,  GLenum,  GLenum,  GLvoid *))hw_render.get_proc_address ("glReadPixels");
   funcs[28].ptr = qglPolygonMode        = (void (*)(GLenum,  GLenum))hw_render.get_proc_address ("glPolygonMode");
   funcs[29].ptr = qglVertexPointer      = (void (*)(GLint,  GLenum,  GLsizei,  const GLvoid *))hw_render.get_proc_address ("glVertexPointer");
   funcs[30].ptr = qglTexCoordPointer    = (void (*)(GLint,  GLenum,  GLsizei,  const GLvoid *))hw_render.get_proc_address ("glTexCoordPointer");
   funcs[31].ptr = qglColorPointer       = (void (*)(GLint,  GLenum,  GLsizei,  const GLvoid *))hw_render.get_proc_address ("glColorPointer");
   funcs[32].ptr = qglDrawElements       = (void (*)(GLenum,  GLsizei,  GLenum,  const GLvoid *))hw_render.get_proc_address ("glDrawElements");
   funcs[33].ptr = qglViewport           = (void (*)(GLint,  GLint,  GLsizei,  GLsizei))hw_render.get_proc_address ("glViewport");
   funcs[34].ptr = qglDeleteTextures     = (void (*)(GLsizei,  const GLuint *))hw_render.get_proc_address ("glDeleteTextures");
   funcs[35].ptr = qglClearStencil       = (void (*)(GLint))hw_render.get_proc_address ("glClearStencil");
   funcs[36].ptr = qglColor4f            = (void (*)(GLfloat,  GLfloat,  GLfloat,  GLfloat))hw_render.get_proc_address ("glColor4f");
   funcs[37].ptr = qglScissor            = (void (*)(GLint,  GLint,  GLsizei,  GLsizei))hw_render.get_proc_address ("glScissor");
   funcs[38].ptr = qglStencilFunc        = (void (*)(GLenum,  GLint,  GLuint))hw_render.get_proc_address ("glStencilFunc");
   funcs[39].ptr = qglStencilOp          = (void (*)(GLenum,  GLenum,  GLenum))hw_render.get_proc_address ("glStencilOp");
   funcs[40].ptr = qglScalef             = (void (*)(GLfloat,  GLfloat,  GLfloat))hw_render.get_proc_address ("glScalef");
   funcs[41].ptr = qglDepthFunc          = (void (*)(GLenum))hw_render.get_proc_address ("glDepthFunc");
   funcs[42].ptr = qglTexEnvi            = (void (*)(GLenum,  GLenum,  GLint))hw_render.get_proc_address ("glTexEnvi");
   funcs[43].ptr = qglAlphaFunc          = (void (*)(GLenum,  GLfloat))hw_render.get_proc_address ("glAlphaFunc");

   if (log_cb) {
      int i;
      for (i = 0; i < GL_FUNCS_NUM; i++) {
         if (!funcs[i].ptr) log_cb(RETRO_LOG_ERROR, "vitaQuakeII: cannot get GL function #%d symbol.\n", i);
      }
   }

   core_glEnable             = qglEnable;
   core_glDisable            = qglDisable;
   core_glEnableClientState  = qglEnableClientState;
   core_glDisableClientState = qglDisableClientState;
   if (core_glEnable && core_glDisable && core_glEnableClientState && core_glDisableClientState)
   {
      qglEnableClientState  = core_client_state_on;
      qglDisableClientState = core_client_state_off;
   }

   return true;
}
#endif

int GLimp_Init( void *hinstance, void *wndproc )
{
   return 0;
}

void GLimp_AppActivate( qboolean active )
{
}

void GLimp_BeginFrame( float camera_separation )
{
   gVertexBuffer = gVertexBufferPtr;
   gColorBuffer = gColorBufferPtr;
   gTexCoordBuffer = gTexCoordBufferPtr;
   qglEnableClientState(GL_VERTEX_ARRAY);
   qglAlphaFunc(GL_GREATER,  0.666);
}

void GLimp_EndFrame (void)
{
}

qboolean GLimp_InitGL (void)
{
   int i;
   indices = (uint16_t*)malloc(sizeof(uint16_t)*MAX_INDICES);
   for (i=0;i<MAX_INDICES;i++){
      indices[i] = i;
   }
   gVertexBufferPtr = (float*)malloc(0x400000);
   gColorBufferPtr = (float*)malloc(0x200000);
   gTexCoordBufferPtr = (float*)malloc(0x200000);
   gl_set = true;
   return true;
}

void GLimp_DeinitGL (void)
{
   if (indices)
      free(indices);
   indices = NULL;

   if (gVertexBufferPtr)
      free(gVertexBufferPtr);
   gVertexBufferPtr = NULL;

   if (gColorBufferPtr)
      free(gColorBufferPtr);
   gColorBufferPtr = NULL;

   if (gTexCoordBufferPtr)
      free(gTexCoordBufferPtr);
   gTexCoordBufferPtr = NULL;

   gl_set = false;
}
#endif

#ifdef HAVE_OPENGL
static void core_gl_resolve(void)
{
   core_glBindBuffer               = (void (APIENTRY *)(GLenum, GLuint))hw_render.get_proc_address("glBindBuffer");
   core_glDisableVertexAttribArray = (void (APIENTRY *)(GLuint))hw_render.get_proc_address("glDisableVertexAttribArray");
   core_glUseProgram               = (void (APIENTRY *)(GLuint))hw_render.get_proc_address("glUseProgram");
   core_glActiveTexture            = (void (APIENTRY *)(GLenum))hw_render.get_proc_address("glActiveTexture");
   core_glGetIntegerv              = (void (APIENTRY *)(GLenum, GLint *))hw_render.get_proc_address("glGetIntegerv");
   core_glStencilMask              = (void (APIENTRY *)(GLuint))hw_render.get_proc_address("glStencilMask");
   core_glFrontFace                = (void (APIENTRY *)(GLenum))hw_render.get_proc_address("glFrontFace");
   core_gl_texture_units           = 0;
   if (core_glGetIntegerv)
      core_glGetIntegerv(CORE_GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &core_gl_texture_units);
   /* (a context without multitexture answers nothing: its one unit) */
   if (core_gl_texture_units < 1)
      core_gl_texture_units = 1;
}

static void core_gl_unbind_units(void)
{
   GLint i;
   if (!core_glActiveTexture)
   {
      qglBindTexture(GL_TEXTURE_2D, 0);
      return;
   }
   for (i = 0; i < core_gl_texture_units; i++)
   {
      core_glActiveTexture(CORE_GL_TEXTURE0 + i);
      qglBindTexture(GL_TEXTURE_2D, 0);
   }
   core_glActiveTexture(CORE_GL_TEXTURE0);
}

static void core_gl_disable_attribs(void)
{
   GLuint i;
   if (core_glDisableVertexAttribArray)
      for (i = 0; i < CORE_GL_MAX_ATTRIB; i++)
         core_glDisableVertexAttribArray(i);
}

/* Before the core draws a frame in a context it shares with the
 * frontend's own drawing */
static void core_gl_bind(void)
{
   if (core_glBindBuffer)
      core_glBindBuffer(CORE_GL_ARRAY_BUFFER, 0);
   core_gl_disable_attribs();
   /* (what ref_gl left them at, which core_gl_unbind changed) */
   qglClearColor(1, 0, 0.5, 0.5);
   qglBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
   if (core_glUseProgram)
      core_glUseProgram(0);
   qglViewport(0, 0, 0, 0);
   core_gl_unbind_units();
}

/* After it */
static void core_gl_unbind(void)
{
   qglBlendFunc(GL_ONE, GL_ZERO);
   if (core_glUseProgram)
      core_glUseProgram(0);
   qglClearColor(0, 0, 0, 0);
   if (core_glStencilMask)
      core_glStencilMask(1);
   if (core_glFrontFace)
      core_glFrontFace(CORE_GL_CCW);
   core_gl_unbind_units();
   core_gl_disable_attribs();
   qglBindFramebuffer(CORE_GL_FRAMEBUFFER, 0);
}
#endif

extern bool shutdown_core;

bool first_reset = true;

#ifdef HAVE_REF_GL
static void context_destroy(void)
{
#ifdef HAVE_RHI
   if (hw_backend)
      rhi_context_destroy();
#endif
   GL_GpuContext(NULL, NULL);
   context_needs_reinit = true;
}

extern void restore_textures(void);
extern void GL_RestoreLightmaps(void);
extern void GL_ContextRestored(void);

static void context_reset(void)
{
   if (!context_needs_reinit)
      return;
#ifdef HAVE_RHI
   if (hw_backend)
   {
      if (!rhi_context_reset(environ_cb, log_cb))
         return;
      GL_GpuContext(NULL, NULL);
      /* (the textures went with the context, and its state) */
      /* (a game that ended on a fatal error has a renderer half made:
       * there is nothing of it to bring back) */
      if (!first_reset && !shutdown_core)
      {
         restore_textures();
         GL_RestoreLightmaps();
         GL_ContextRestored();
      }
      first_reset = false;
      context_needs_reinit = false;
      return;
   }
#endif
#ifdef HAVE_OPENGL
   if (!is_soft_render) {
      initialize_gl();
      core_gl_resolve();
      GL_GpuContext((gpuproc_t)hw_render.get_proc_address, log_cb);
      /* (a game that ended on a fatal error has a renderer half made:
       * there is nothing of it to bring back) */
      if (!first_reset && !shutdown_core)
      {
         restore_textures();
         GL_RestoreLightmaps();
         GL_ContextRestored();
      }
      first_reset = false;
   }
#endif
   context_needs_reinit = false;
}
#endif

#ifdef HAVE_OPENGL
bool initialize_opengl(void)
{
   memset(&hw_render, 0, sizeof(hw_render));
   hw_render.context_type       = RETRO_HW_CONTEXT_OPENGL;
   hw_render.context_reset      = context_reset;
   hw_render.context_destroy    = context_destroy;
   hw_render.stencil            = true;
   hw_render.depth              = true;
   hw_render.bottom_left_origin = true;
   hw_render.cache_context      = false;

   if (!environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw_render))
   {
      log_cb(RETRO_LOG_ERROR, "Could not get an OpenGL context.\n");
      return false;
   }

   if (environ_cb(RETRO_ENVIRONMENT_SET_HW_SHARED_CONTEXT, NULL))
      libretro_shared_context = true;
   else
      libretro_shared_context = false;

   return true;
}
#endif

#ifdef HAVE_RHI
/* ref_gl on @backend: asks the frontend for its context */
static bool initialize_rhi(const rhi_backend_t *backend)
{
   memset(&rhi_hw_render, 0, sizeof(rhi_hw_render));
   backend->setup(&rhi_hw_render, environ_cb);
   rhi_hw_render.context_reset   = context_reset;
   rhi_hw_render.context_destroy = context_destroy;
   /* (deko3d, with a frontend that has not the library) */
   if (rhi_hw_render.context_type == RETRO_HW_CONTEXT_NONE)
      return false;
   if (!environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &rhi_hw_render))
      return false;
   if (backend->caps & RHI_CAP_UPSCALER)
   {
      /* The frontend makes a context for its temporal upscaler only for
       * a core that asked before the context is made; the interface
       * itself comes at context reset */
      const struct retro_hw_render_upscaler_interface *upscaler = NULL;
      environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_UPSCALER_INTERFACE, (void*)&upscaler);
   }
   hw_backend = backend;
   rhi_install(backend);
   return true;
}
#endif

#ifdef HAVE_REF_GL
/* The hardware renderer the option asks for, else one the frontend
 * takes: "auto" is the one of the frontend's own video driver */
static bool initialize_hw_renderer(void)
{
#ifdef HAVE_RHI
   static const char *const names[] =
   {
      /* (a Mac's own before MoltenVK's) */
#ifdef HAVE_METAL
      "metal",
#endif
      "vulkan", "d3d11", "d3d12", "d3d9",
#ifdef HAVE_DEKO3D
      "deko3d",
#endif
   };
   const rhi_backend_t *wanted = rhi_backend_find(renderer_option);
   unsigned i;
   if (!strcmp(renderer_option, "auto"))
   {
      unsigned preferred = RETRO_HW_CONTEXT_NONE;
      if (environ_cb(RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER, &preferred))
         wanted = rhi_backend_for_context(preferred);
   }
   if (wanted && initialize_rhi(wanted))
      return true;
#endif
#ifdef HAVE_OPENGL
   if (initialize_opengl())
      return true;
#endif
#ifdef HAVE_RHI
   for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
   {
      const rhi_backend_t *backend = rhi_backend_find(names[i]);
      if (backend && backend != wanted && initialize_rhi(backend))
         return true;
   }
#endif
   return false;
}
#endif

/* sys.c */
#include <sys/types.h>
#include <sys/stat.h>
#include <errno.h>
#include <stdio.h>
#include <unistd.h>

#include "errno.h"

/* Deterministic, frame-driven millisecond clock: advanced by the frame's share
   of a second once per retro_run frame (no wall-clock dependency), which keeps the core
   reproducible for run-ahead, netplay and demo playback. Read directly across
   the engine wherever a millisecond timestamp is needed. */
int	curtime;
char cmd_line[256];

static byte	*membase    = NULL;
static int  hunkmaxsize = 0;
static int  cursize     = 0;

bool shutdown_core = false;
/* True only while retro_deinit() is tearing the engine down. Sys_Quit()
 * (reached via CL_Quit_f -> Com_Quit) must not ask the frontend to shut down
 * in that case: the frontend is already unloading us, and firing
 * RETRO_ENVIRONMENT_SHUTDOWN re-entrantly during Close Content can crash it. */
static bool in_retro_deinit = false;

netadr_t	net_local_adr;

extern int rumble_tick;

int scr_width = 960;
int scr_height = 544;
float scr_aspect = 960.0f / 544.0f;

void *GetGameAPI (void *import);
/* A console on the link bus is the address 10.0.0.<its index there> */
#define LINK_NET 10
/* (a message of the link carries any packet the game sends) */
typedef char link_carries_a_packet[LINK_MAX_PACKET >= MAX_MSGLEN ? 1 : -1];

/* A turn of a connection being made across the link: the server answers
 * what has come, the client reads its answers and sends on. */
static void Link_Turn (void)
{
   Qcommon_LinkTurn ();
}

/* The tag of the connection a packet out belongs to (set around
 * NET_SendPacket by the netchan) and of the one the last packet in came
 * with: libretro_link.h has why. */
unsigned	net_link_tag_out;
unsigned	net_link_tag_in;

qboolean NET_IsLinkAdr (netadr_t a)
{
   return a.type == NA_IP && a.ip[0] == LINK_NET;
}

/* A number no other console's server gives out, as good as: from when it
 * is asked for, where this console sits, how many were asked for and who
 * plays here. Nothing here is random - two consoles started alike run
 * alike - but no two are in one place at one time. Never 0. */
static unsigned	link_given;

int NET_LinkChallenge (void)
{
   const char		*name = Cvar_VariableString ("name");
   unsigned			h = 2166136261u;

   h = (h ^ (unsigned)curtime) * 16777619u;
   h = (h ^ (unsigned)(Link_Index () + 1)) * 16777619u;
   h = (h ^ ++link_given) * 16777619u;
   while (*name)
      h = (h ^ (unsigned char)*name++) * 16777619u;
   h ^= h >> 15;
   h &= 0x7fffffff;
   return h ? (int)h : 1;
}

/* For the menu: LINK_* of libretro_link.h */
int NET_LinkState (unsigned *consoles)
{
   return Link_State (consoles);
}

qboolean	NET_CompareAdr (netadr_t a, netadr_t b)
{
   if (a.ip[0] == b.ip[0] && a.ip[1] == b.ip[1] && a.ip[2] == b.ip[2] && a.ip[3] == b.ip[3] && a.port == b.port)
      return true;
   return false;
}

void NET_Init (void)
{

}

#define	LOOPBACK	0x7f000001

#define	MAX_LOOPBACK	4

typedef struct
{
   byte	data[MAX_MSGLEN];
   int		datalen;
} loopmsg_t;

typedef struct
{
   loopmsg_t	msgs[MAX_LOOPBACK];
   int			get, send;
} loopback_t;

loopback_t	loopbacks[2];
/* Packets put on the loop, either way: what tells a connection that is
 * still talking from one that waits (CL_LocalConnect) */
unsigned	net_loop_sent;

qboolean	NET_GetLoopPacket (netsrc_t sock, netadr_t *net_from, sizebuf_t *net_message)
{
   int		i;
   loopback_t	*loop;

   loop = &loopbacks[sock];

   if (loop->send - loop->get > MAX_LOOPBACK)
      loop->get = loop->send - MAX_LOOPBACK;

   if (loop->get >= loop->send)
      return false;

   i = loop->get & (MAX_LOOPBACK-1);
   loop->get++;

   memcpy (net_message->data, loop->msgs[i].data, loop->msgs[i].datalen);
   net_message->cursize = loop->msgs[i].datalen;
   *net_from = net_local_adr;
   return true;

}


void NET_SendLoopPacket (netsrc_t sock, int length, void *data, netadr_t to)
{
   int		i;
   loopback_t	*loop;

   loop = &loopbacks[sock^1];

   i = loop->send & (MAX_LOOPBACK-1);
   loop->send++;
   net_loop_sent++;

   memcpy (loop->msgs[i].data, data, length);
   loop->msgs[i].datalen = length;
}

qboolean	NET_CompareBaseAdr (netadr_t a, netadr_t b)
{
   if (a.type != b.type)
      return false;

   if (a.type == NA_LOOPBACK)
      return true;

   if (a.type == NA_IP)
   {
      if (a.ip[0] == b.ip[0] && a.ip[1] == b.ip[1] && a.ip[2] == b.ip[2] && a.ip[3] == b.ip[3])
         return true;
      return false;
   }

   if (a.type == NA_IPX)
   {
      if ((memcmp(a.ipx, b.ipx, 10) == 0))
         return true;
      return false;
   }
   return false;
}

char	*NET_AdrToString (netadr_t a)
{
   static	char	s[64];

   if (a.type == NA_IP)
      Com_sprintf (s, sizeof(s), "link:%i", a.ip[3]);
   else
      Com_sprintf (s, sizeof(s), "loopback");
   return s;
}

qboolean	NET_StringToAdr (char *s, netadr_t *a)
{
   memset (a, 0, sizeof(*a));
   a->type = NA_LOOPBACK;
   /* "link:N": the console at index N of the link bus */
   if (s && !strncmp (s, "link:", 5) && s[5] >= '0' && s[5] <= '9')
   {
      int index = atoi (s + 5);
      if (index < 0 || index > 254)
         return false;
      a->type = NA_IP;
      a->ip[0] = LINK_NET;
      a->ip[3] = (byte)index;
   }
   return true;
}

void NET_SendPacket (netsrc_t sock, int length, void *data, netadr_t to)
{
   if ( to.type == NA_LOOPBACK )
   {
      NET_SendLoopPacket (sock, length, data, to);
      return;
   }
   /* (a client's packets are for servers, a server's for clients) */
   if ( to.type == NA_BROADCAST )
      Link_Send (sock ^ 1, -1, 0, data, length);
   else if ( to.type == NA_IP && to.ip[0] == LINK_NET )
      /* (a connection's packet finds its other end by its tag) */
      Link_Send (sock ^ 1, net_link_tag_out ? -1 : to.ip[3], net_link_tag_out, data, length);
}

/* As the sockets of a network were: the link port is attached while a
 * game others can join is hosted, looked for or joined, and not in a
 * game of one. */
void	NET_Config (qboolean multiplayer)
{
   Link_Config (multiplayer);
}

qboolean	NET_IsLocalAddress (netadr_t adr)
{
   return NET_CompareAdr (adr, net_local_adr);
}

qboolean	NET_GetPacket (netsrc_t sock, netadr_t *net_from, sizebuf_t *net_message)
{
   int from = 0, len = 0;

   if (NET_GetLoopPacket (sock, net_from, net_message))
      return true;

   net_link_tag_in = 0;
   if (Link_Recv (sock, &from, &net_link_tag_in, net_message->data, net_message->maxsize, &len))
   {
      memset (net_from, 0, sizeof(*net_from));
      net_from->type = NA_IP;
      net_from->ip[0] = LINK_NET;
      net_from->ip[3] = (byte)from;
      net_from->port = BigShort (sock == NS_SERVER ? PORT_CLIENT : PORT_SERVER);
      net_message->cursize = len;
      return true;
   }

   return false;
}

void GLimp_Shutdown( void )
{

}

static void extract_directory(char *out_dir, const char *in_dir, size_t size)
{
   size_t len;

   fill_pathname_parent_dir(out_dir, in_dir, size);

   /* Remove trailing slash, if required (either kind: a path may come
    * with forward slashes on Windows too) */
   len = strlen(out_dir);
   if ((len > 0) &&
         (out_dir[len - 1] == '/' || out_dir[len - 1] == '\\'))
      out_dir[len - 1] = '\0';

   /* If parent directory is an empty string,
    * must set it to '.' */
   if (string_is_empty(out_dir))
      strlcpy(out_dir, ".", size);
}

int y = 20;
static void LOG_FILE(const char *format, ...)
{
   va_list arg;
   va_start(arg, format);
   char msg[512];
   vsnprintf(msg, 500, format, arg);
   va_end(arg);
   if (log_cb)
      log_cb(RETRO_LOG_DEBUG, "LOG2FILE: %s", msg);
}

/* (what is not to be played, or no longer, is told of on the screen;
 * false, for a load to return) */
static bool told_why(const char *why, unsigned seconds)
{
   unsigned msg_interface_version = 0;
   environ_cb(RETRO_ENVIRONMENT_GET_MESSAGE_INTERFACE_VERSION, &msg_interface_version);

   if (msg_interface_version >= 1)
   {
      struct retro_message_ext msg;

      msg.msg      = why;
      msg.duration = seconds * 1000;
      msg.priority = 3;
      msg.level    = RETRO_LOG_ERROR;
      msg.target   = RETRO_MESSAGE_TARGET_ALL;
      msg.type     = RETRO_MESSAGE_TYPE_NOTIFICATION;
      msg.progress = -1;

      environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &msg);
   }
   else
   {
      struct retro_message msg;

      msg.msg    = why;
      msg.frames = seconds * (unsigned)framerate;

      environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &msg);
   }
   return false;
}

void Sys_Error (char *error, ...)
{
   char str[512] = { 0 };
   va_list		argptr;

   va_start (argptr,error);
   vsnprintf (str,512, error, argptr);
   va_end (argptr);
   LOG_FILE("Sys_Error: %s", str);
   /* (the first is the one that ended it) */
   if (!in_retro_deinit && !shutdown_core)
   {
      char why[600];
      size_t len;

      snprintf(why, sizeof(why), "The game had to stop: %s", str);
      for (len = strlen(why); len && why[len - 1] == '\n'; )
         why[--len] = '\0';
      told_why(why, 10);
   }
   Sys_Quit();
}

void Sys_Quit (void)
{
   LOG_FILE("Sys_Quit called");
   /* Only request a frontend shutdown for an engine-initiated quit (from
    * retro_run). During retro_deinit the frontend is already unloading us,
    * so re-requesting a shutdown is both wrong and can crash Close Content. */
   if (!in_retro_deinit)
      environ_cb(RETRO_ENVIRONMENT_SHUTDOWN, NULL);
   shutdown_core = true;
}

void Sys_UnloadGame (void)
{

} 

/* The game modules built into the core: the base game, the three
 * mission packs and Capture the Flag.  Each pack's names carry its prefix (its
 * header/rename.h) and it has its own copy of the shared code, whose
 * byte order pointers are set before the module is entered. */
static unsigned boot_game_module = 0;

void *rogue_GetGameAPI (void *import);
void *xatrix_GetGameAPI (void *import);
void *zaero_GetGameAPI (void *import);
void *ctf_GetGameAPI (void *import);
void rogue_Swap_Init (void);
void xatrix_Swap_Init (void);
void zaero_Swap_Init (void);
void ctf_Swap_Init (void);

static const struct
{
   const char *dir;
   const char *title;
   void *(*api)(void *import);
   void (*swap_init)(void);
} game_modules[] = {
   { "baseq2", "Quake II",                 GetGameAPI,        NULL             },
   { "rogue",  "Quake II - Ground Zero",   rogue_GetGameAPI,  rogue_Swap_Init  },
   { "xatrix", "Quake II - The Reckoning", xatrix_GetGameAPI, xatrix_Swap_Init },
   { "zaero",  "Quake II - Zaero",         zaero_GetGameAPI,  zaero_Swap_Init  },
   { "ctf",    "Quake II - Capture the Flag", ctf_GetGameAPI,  ctf_Swap_Init    },
   { "base",   "Heretic II",               GetGameAPI,        NULL             },
   /* (Heretic II's directory has the same name: which of the two it is, the
    * packs in it say - see game_module_for_content) */
   { "base",   "Soldier of Fortune",       GetGameAPI,        NULL             }
};

#define GAME_MODULE_COUNT (sizeof(game_modules) / sizeof(game_modules[0]))

/* The module for a game directory; any other directory is a mod of the
 * base game's code. */
static unsigned game_module_for_dir(const char *dir)
{
   unsigned i;
   for (i = 1; dir && i < GAME_MODULE_COUNT; i++)
      if (string_is_equal_noncase(dir, game_modules[i].dir))
         return i;
   return 0;
}

/* The module for the pack that was opened. A "base" that Heretic II's
 * pack was not opened from (Htic2-0.pak) is Soldier of Fortune's. */
static unsigned game_module_for_content(const char *path, const char *dir)
{
   unsigned i       = game_module_for_dir(path_basename(dir));
   const char *file = path_basename(path);
   if (i == GAME_MODULE_HERETIC2 && !string_starts_with_case_insensitive(file, "htic2"))
      i = GAME_MODULE_SOF;
   return i;
}

static bool game_is(unsigned module)
{
   return boot_game_module == module;
}

void *Sys_GetGameAPI (void *parms)
{
   unsigned i = game_module_for_dir(Cvar_VariableString("game"));
   if (i == GAME_MODULE_HERETIC2 && Cvar_VariableValue("sof"))
      i = GAME_MODULE_SOF;
   if (log_cb)
      log_cb(RETRO_LOG_INFO, "vitaQuakeII: game module %s (%s).\n",
            game_modules[i].dir, game_modules[i].title);
   if (game_modules[i].swap_init)
      game_modules[i].swap_init();
   return game_modules[i].api(parms);
}


char *Sys_ConsoleInput (void)
{
   return NULL;
}

/* What the game prints goes to the frontend's log as well as to its own
 * console. */
void Sys_ConsoleOutput (char *string)
{
   if (log_cb && string && string[0])
      log_cb(RETRO_LOG_DEBUG, "%s", string);
}

void utf2ascii(char* dst, uint16_t* src)
{
   if(!src || !dst)return;
   while(*src)*(dst++)=(*(src++))&0xFF;
   *dst=0x00;
}

void Sys_DefaultConfig(void)
{
   /* ("set": the variables are not there yet for their names to be
    * commands) */
   Cbuf_AddText ("set lookstrafe \"1.000000\"\n");
   Cbuf_AddText ("set lookspring \"0.000000\"\n");
}

extern menufield_s s_maxclients_field;
char *targetKeyboard;
void Sys_SetKeys(uint32_t keys, uint32_t state){
   Key_Event(keys, state, curtime);
}

void retro_set_controller_port_device(unsigned port, unsigned device)
{
   struct retro_core_option_display option_display;
   size_t opt_idx;

   if (port > 0)
      return;

   switch (device)
   {
      case RETRO_DEVICE_JOYPAD:
         quake_input_device = RETRO_DEVICE_JOYPAD;
         break;
      case RETRO_DEVICE_KEYBOARD:
         quake_input_device = RETRO_DEVICE_KEYBOARD;
         break;
      default:
         if (log_cb)
            log_cb(RETRO_LOG_INFO,
                  "Invalid libretro controller device, using default: RETRO_DEVICE_JOYPAD\n");
         quake_input_device = RETRO_DEVICE_JOYPAD;
         break;
   }

   /* Update internal input binds */
   if (!first_boot)
      set_input_binds();

   /* Show/hide keyboard mapping options */
   option_display.visible = (quake_input_device ==
         RETRO_DEVICE_KEYBOARD);

   for (opt_idx = 0; opt_idx < INPUT_KB_MAP_OPTIONS_LEN; opt_idx++)
   {
      option_display.key = input_kb_map_options[opt_idx].key;
      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY,
            &option_display);
   }
}

#define SET_BOUND_KEY_PAD(ret, id) Sys_SetKeys(input_binds_pad[id].keynum, (ret & (1 << id)) ? 1 : 0)

/* ------------------------------------------------------------------ */
/* Keyboard and mouse                                                    */
/* ------------------------------------------------------------------ */

/* The whole keyboard goes to the engine, key for key, as on the machine
 * the game was written for: the console is typed in, the number keys are
 * the weapons, and what the game's own key menu binds is bound. The
 * "Keyboard Mapping" options stay what they were - the key of each action
 * - and are put on top of the game's own binds (set_input_binds).
 *
 * The frontend's keys are read as held or not every frame; a press is the
 * frame one goes down. A key held where text is typed comes again after
 * KB_REPEAT_DELAY ms and then every KB_REPEAT_RATE (the engine takes that
 * from Backspace and the paging keys and from no other). */
#define KB_REPEAT_DELAY 400
#define KB_REPEAT_RATE  40

/* The engine's key for a frontend's, 0 for one it has none for */
static int kb_quake_key(unsigned id)
{
   static const unsigned char keypad[] = {
      K_KP_INS, K_KP_END, K_KP_DOWNARROW, K_KP_PGDN, K_KP_LEFTARROW,
      K_KP_5, K_KP_RIGHTARROW, K_KP_HOME, K_KP_UPARROW, K_KP_PGUP };

   if (id >= RETROK_SPACE && id <= RETROK_z)
      return (int)id;            /* (what prints: the same in both) */
   if (id >= RETROK_KP0 && id <= RETROK_KP9)
      return keypad[id - RETROK_KP0];
   if (id >= RETROK_F1 && id <= RETROK_F12)
      return K_F1 + (int)(id - RETROK_F1);
   switch (id)
   {
      case RETROK_BACKSPACE:   return K_BACKSPACE;
      case RETROK_TAB:         return K_TAB;
      case RETROK_RETURN:      return K_ENTER;
      case RETROK_PAUSE:       return K_PAUSE;
      case RETROK_ESCAPE:      return K_ESCAPE;
      case RETROK_DELETE:      return K_DEL;
      case RETROK_KP_PERIOD:   return K_KP_DEL;
      case RETROK_KP_DIVIDE:   return K_KP_SLASH;
      case RETROK_KP_MULTIPLY: return '*';
      case RETROK_KP_MINUS:    return K_KP_MINUS;
      case RETROK_KP_PLUS:     return K_KP_PLUS;
      case RETROK_KP_ENTER:    return K_KP_ENTER;
      case RETROK_KP_EQUALS:   return '=';
      case RETROK_UP:          return K_UPARROW;
      case RETROK_DOWN:        return K_DOWNARROW;
      case RETROK_RIGHT:       return K_RIGHTARROW;
      case RETROK_LEFT:        return K_LEFTARROW;
      case RETROK_INSERT:      return K_INS;
      case RETROK_HOME:        return K_HOME;
      case RETROK_END:         return K_END;
      case RETROK_PAGEUP:      return K_PGUP;
      case RETROK_PAGEDOWN:    return K_PGDN;
      case RETROK_LSHIFT:
      case RETROK_RSHIFT:      return K_SHIFT;
      case RETROK_LCTRL:
      case RETROK_RCTRL:       return K_CTRL;
      case RETROK_LALT:
      case RETROK_RALT:        return K_ALT;
      default:                 break;
   }
   return 0;
}

/* The key a press of @id is for the engine, where the keys go now. In a
 * menu the keys of the mapping options are what they have always been
 * there - the four directions, select, back - unless the menu is waiting
 * for a key to bind; the "show menu" key is Escape everywhere; anything
 * else is itself - and so is every key while a field of text is under
 * the menu's cursor, where they are its letters. */
static int kb_key_now(unsigned id)
{
   extern int      key_waiting;
   extern qboolean menu_cursor_in_field;
   unsigned        type;

   if (cls.key_dest == key_console || cls.key_dest == key_message || key_waiting == -1
         || (cls.key_dest == key_menu && menu_cursor_in_field && id != RETROK_ESCAPE))
      return kb_quake_key(id);
   for (type = 0; type < KB_KEY_LAST; type++)
   {
      if (input_kb_map[type] != id)
         continue;
      if (type == KB_KEY_MENU_SHOW)
         return K_ESCAPE;
      if (cls.key_dest != key_menu)
         break;
      switch (type)
      {
         case KB_KEY_UP:          return K_UPARROW;
         case KB_KEY_DOWN:        return K_DOWNARROW;
         case KB_KEY_LEFT:        return K_LEFTARROW;
         case KB_KEY_RIGHT:       return K_RIGHTARROW;
         case KB_KEY_MENU_SELECT: return K_ENTER;
         case KB_KEY_MENU_CANCEL: return K_ESCAPE;
         default:                 break;
      }
   }
   return kb_quake_key(id);
}

/* (per frontend key: the engine's key it went down as, and when it
 * next comes again) */
static unsigned char kb_sent[RETROK_LAST];
static int           kb_again[RETROK_LAST];
static unsigned char kb_buttons[5];
/* (what the mouse moved in the frame before) */
static int           mx_prev, my_prev;

static void kb_send_keys(void)
{
   static const struct { unsigned id; int key; } mouse[5] = {
      { RETRO_DEVICE_ID_MOUSE_LEFT,     K_MOUSE1 },
      { RETRO_DEVICE_ID_MOUSE_RIGHT,    K_MOUSE2 },
      { RETRO_DEVICE_ID_MOUSE_MIDDLE,   K_MOUSE3 },
      { RETRO_DEVICE_ID_MOUSE_BUTTON_4, K_MOUSE4 },
      { RETRO_DEVICE_ID_MOUSE_BUTTON_5, K_MOUSE5 } };
   size_t   i;
   int      wheel;

   for (i = 0; i < INPUT_KB_KEYS_LEN; i++)
   {
      const unsigned id   = input_kb_keys[i].id;
      const bool     down = id < RETROK_LAST && input_cb(0, RETRO_DEVICE_KEYBOARD, 0, id);

      if (id >= RETROK_LAST)
         continue;
      if (down && !kb_sent[id])
      {
         const int key = kb_key_now(id);
         if (!key)
            continue;
         kb_sent[id]  = (unsigned char)key;
         kb_again[id] = curtime + KB_REPEAT_DELAY;
         Key_Event(key, true, curtime);
      }
      else if (!down && kb_sent[id])
      {
         Key_Event(kb_sent[id], false, curtime);
         kb_sent[id] = 0;
      }
      else if (down && cls.key_dest != key_game && curtime - kb_again[id] >= 0)
      {
         kb_again[id] = curtime + KB_REPEAT_RATE;
         Key_Event(kb_sent[id], true, curtime);
      }
   }

   for (i = 0; i < 5; i++)
   {
      const bool down = input_cb(0, RETRO_DEVICE_MOUSE, 0, mouse[i].id) != 0;
      if (down != (kb_buttons[i] != 0))
      {
         kb_buttons[i] = down;
         Key_Event(mouse[i].key, down, curtime);
      }
   }

   /* The wheel: a turn is a key pressed and let go. In a menu it is the
    * cursor, in the console it pages back and forth. */
   wheel = (input_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_WHEELUP) ? 1 : 0)
         - (input_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_WHEELDOWN) ? 1 : 0);
   if (wheel)
   {
      int key = wheel > 0 ? K_MWHEELUP : K_MWHEELDOWN;
      if (cls.key_dest == key_menu && !SofMenu_Up())
         key = wheel > 0 ? K_UPARROW : K_DOWNARROW;
      else if (cls.key_dest == key_console)
         key = wheel > 0 ? K_PGUP : K_PGDN;
      Key_Event(key, true, curtime);
      Key_Event(key, false, curtime);
   }
}

void Sys_SendKeyEvents (void)
{
   int16_t ret = 0;

   if (!poll_cb)
      return;

   poll_cb();

   if (!input_cb)
      return;

   /* (Soldier of Fortune's menus have a pointer) */
   if (SofMenu_Up())
   {
      if (quake_input_device == RETRO_DEVICE_KEYBOARD)
         SofMenu_Point(input_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_X),
               input_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_Y),
               input_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_LEFT) != 0);
      else
      {
         float x = input_cb(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X);
         float y = input_cb(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y);

         /* (across the picture in a second or so) */
         x = (x > analog_deadzone || x < -analog_deadzone) ? x / ANALOG_RANGE : 0;
         y = (y > analog_deadzone || y < -analog_deadzone) ? y / ANALOG_RANGE : 0;
         SofMenu_Point(x * scr_width * cls.frametime, y * scr_width * cls.frametime, false);
      }
   }

   if (quake_input_device == RETRO_DEVICE_KEYBOARD)
      kb_send_keys();
   else
   {
      if (libretro_supports_bitmasks)
         ret = input_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_MASK);
      else
      {
         unsigned i;
         for (i = RETRO_DEVICE_ID_JOYPAD_B; i <= RETRO_DEVICE_ID_JOYPAD_R3; i++)
         {
            if (input_cb(0, RETRO_DEVICE_JOYPAD, 0, i))
               ret |= (1 << i);
         }
      }

      /* Open Inventory */
      SET_BOUND_KEY_PAD(ret, RETRO_DEVICE_ID_JOYPAD_LEFT);

      /* Inventory Previous */
      SET_BOUND_KEY_PAD(ret, RETRO_DEVICE_ID_JOYPAD_UP);

      /* Inventory Next */
      SET_BOUND_KEY_PAD(ret, RETRO_DEVICE_ID_JOYPAD_DOWN);

      /* Use Inventory Item */
      SET_BOUND_KEY_PAD(ret, RETRO_DEVICE_ID_JOYPAD_RIGHT);

      /* Next Weapon */
      SET_BOUND_KEY_PAD(ret, RETRO_DEVICE_ID_JOYPAD_Y);

      /* Run */
      SET_BOUND_KEY_PAD(ret, RETRO_DEVICE_ID_JOYPAD_L);

      /* Crouch / Descend */
      SET_BOUND_KEY_PAD(ret, RETRO_DEVICE_ID_JOYPAD_R);

      /* Jump / Climb */
      SET_BOUND_KEY_PAD(ret, RETRO_DEVICE_ID_JOYPAD_L2);

      /* Attack */
      SET_BOUND_KEY_PAD(ret, RETRO_DEVICE_ID_JOYPAD_R2);

      /* Drop Inventory Item */
      SET_BOUND_KEY_PAD(ret, RETRO_DEVICE_ID_JOYPAD_R3);

      /* Show / Hide Help Computer */
      SET_BOUND_KEY_PAD(ret, RETRO_DEVICE_ID_JOYPAD_SELECT);

      /* Note: Menu open/cancel/select keys are
       * arbitrarily hard-coded
       * > Show Menu: K_ESCAPE
       * > Cancel: K_AUX4
       * > Select: K_AUX1 */

      /* Show Menu */
      SET_BOUND_KEY_PAD(ret, RETRO_DEVICE_ID_JOYPAD_START);

      /* Menu Cancel */
      SET_BOUND_KEY_PAD(ret, RETRO_DEVICE_ID_JOYPAD_B);

      /* Menu Select */
      SET_BOUND_KEY_PAD(ret, RETRO_DEVICE_ID_JOYPAD_A);

      /* Second Fire */
      if (game_is(GAME_MODULE_SOF))
         SET_BOUND_KEY_PAD(ret, RETRO_DEVICE_ID_JOYPAD_X);
   }

   sys_frame_time = curtime;
}


void Sys_AppActivate (void)
{
}

void Sys_CopyProtect (void)
{
}

char *Sys_GetClipboardData( void )
{
   return NULL;
}

void *Hunk_Begin (int maxsize)
{
   /* Reserve the whole max up front, but let the OS commit pages lazily.
    * calloc() returns zero-filled memory exactly as malloc()+memset() did,
    * but on virtual-memory targets a large allocation is backed by fresh
    * zero pages that only fault in -- and only cost anything -- when they
    * are actually written. A level typically touches just a few MB of a
    * reservation that can be tens of MB (16 MB per brush model, 2 MB per
    * alias model), so the old unconditional memset of the entire max was
    * mostly zeroing memory that never got read; it measured ~40 ms of pure
    * waste across a single level's model loads. Targets without an MMU
    * still zero eagerly inside calloc(), so this is break-even there and a
    * clear win everywhere else -- never worse than before. */
   hunkmaxsize = maxsize;
   cursize     = 0;
   membase     = calloc(1, hunkmaxsize);

   if (!membase)
   {
      hunkmaxsize = 0;
      Com_Error(ERR_DROP, "Hunk_Begin: no %d bytes to be had", maxsize);
   }

   return (void*)membase;
}

void *Hunk_Alloc (int size)
{
   byte *buf;

   /* round to cacheline */
   size = (size+31)&~31;

   /* More than the room begun with: the load is dropped (a file can ask
    * for this), and only with no frame to drop back to is it fatal. */
   if (size < 0 || size > hunkmaxsize - cursize)
   {
      Com_Error(ERR_DROP, "Hunk_Alloc: %d bytes more than the %d begun with", size, hunkmaxsize);
      Sys_Error("Hunk_Alloc overflow");
      return NULL;
   }

   buf = membase + cursize;
   cursize += size;

   return buf;
}

int Hunk_End (void)
{
   /* We would prefer to shrink the allocated memory
    * buffer to 'cursize' bytes here, but there exists
    * no robust cross-platform method for doing this
    * given that pointers to arbitrary locations in
    * the buffer are stored and used throughout the
    * codebase...
    * (i.e. realloc() would invalidate these pointers,
    * and break everything)
    * Attempts were made to allocate hunks dynamically,
    * storing them in an RBUF array - but the codebase
    * plays such dirty tricks with the returned pointers
    * that this turned out to be impractical (it would
    * have required a major rewrite of the renderers...) */
   return cursize;
}

void Hunk_Free (void *base)
{
   if (base == membase)
      membase = NULL;

   if (base)
      free(base);
}

void Sys_Mkdir (char *path)
{
   if (string_is_empty(path) ||
         path_is_directory(path))
      return;

   path_mkdir(path);
}

static	char	findbase[MAX_OSPATH];
static	char	findpath[MAX_OSPATH * 2];
static	char	findpattern[MAX_OSPATH];
static	RDIR	*fdir = NULL;

/* Forward declarations */
static int glob_match(const char *pattern, const char *text);

/* Like glob_match, but match PATTERN against any final segment of TEXT.  */
static int glob_match_after_star(const char *pattern, const char *text)
{
   register const char *p = pattern, *t = text;
   register char c, c1;

   while ((c = *p++) == '?' || c == '*')
      if (c == '?' && *t++ == '\0')
         return 0;

   if (c == '\0')
      return 1;

   if (c == '\\')
      c1 = *p;
   else
      c1 = c;

   while (1) {
      if ((c == '[' || *t == c1) && glob_match(p - 1, t))
         return 1;
      if (*t++ == '\0')
         return 0;
   }
}

/* Match the pattern PATTERN against the string TEXT;
   return 1 if it matches, 0 otherwise.
   A match means the entire string TEXT is used up in matching.
   In the pattern string, `*' matches any sequence of characters,
   `?' matches any character, [SET] matches any character in the specified set,
   [!SET] matches any character not in the specified set.
   A set is composed of characters or ranges; a range looks like
   character hyphen character (as in 0-9 or A-Z).
   [0-9a-zA-Z_] is the set of characters allowed in C identifiers.
   Any other character in the pattern must be matched exactly.
   To suppress the special syntactic significance of any of `[]*?!-\',
   and match the character exactly, precede it with a `\'.
 */
static int glob_match(const char *pattern, const char *text)
{
   register const char *p = pattern, *t = text;
   register char c;

   while ((c = *p++) != '\0')
      switch (c) {
         case '?':
            if (*t == '\0')
               return 0;
            else
               ++t;
            break;

         case '\\':
            if (*p++ != *t++)
               return 0;
            break;

         case '*':
            return glob_match_after_star(p, t);

         case '[':
            {
               register char c1 = *t++;
               int invert;

               if (!c1)
                  return (0);

               invert = ((*p == '!') || (*p == '^'));
               if (invert)
                  p++;

               c = *p++;
               while (1) {
                  register char cstart = c, cend = c;

                  if (c == '\\') {
                     cstart = *p++;
                     cend = cstart;
                  }
                  if (c == '\0')
                     return 0;

                  c = *p++;
                  if (c == '-' && *p != ']') {
                     cend = *p++;
                     if (cend == '\\')
                        cend = *p++;
                     if (cend == '\0')
                        return 0;
                     c = *p++;
                  }
                  if (c1 >= cstart && c1 <= cend)
                     goto match;
                  if (c == ']')
                     break;
               }
               if (!invert)
                  return 0;
               break;

match:
               /* Skip the rest of the [...] construct that already matched.  */
               while (c != ']') {
                  if (c == '\0')
                     return 0;
                  c = *p++;
                  if (c == '\0')
                     return 0;
                  else if (c == '\\')
                     ++p;
               }
               if (invert)
                  return 0;
               break;
            }

         default:
            if (c != *t++)
               return 0;
      }

   return *t == '\0';
}

char *Sys_FindFirst (char *path, unsigned musthave, unsigned canhave)
{
   char *p;

   if (fdir != NULL)
      Sys_Error ("Sys_BeginFind without close");

   COM_FilePath (path, findbase);
   strcpy(findbase, path);

   if ((p = strrchr(findbase, '/')) != NULL) {
      *p = 0;
      strcpy(findpattern, p + 1);
   } else
      strcpy(findpattern, "*");

   if (strcmp(findpattern, "*.*") == 0)
      strcpy(findpattern, "*");

   fdir = retro_opendir(findbase);
   if (fdir == NULL)
      return NULL;
   while ((retro_readdir(fdir)) > 0)
   {
      if (!*findpattern || 
            glob_match(findpattern, retro_dirent_get_name(fdir)))
      {
         sprintf (findpath, "%s/%s", findbase, retro_dirent_get_name(fdir));
         return findpath;
      }
   }
   return NULL;
}

char *Sys_FindNext (unsigned musthave, unsigned canhave)
{
   if (fdir == NULL)
      return NULL;
   while ((retro_readdir(fdir)) > 0)
   {
      if (!*findpattern || glob_match(findpattern, retro_dirent_get_name(fdir)))
      {
         sprintf (findpath, "%s/%s", findbase, retro_dirent_get_name(fdir));
         return findpath;
      }
   }
   return NULL;
}

void Sys_FindClose (void)
{
   if (fdir != NULL)
      retro_closedir(fdir);

   fdir = NULL;
}

void	Sys_Init (void)
{
}

extern void IN_StopRumble();

static int invert_y_axis = 1;

/*============================================================================= */

/* Only discrete framerates are permitted
 * > Note that 40 fps is unsupported (internal
 *   SFX resampling fails at this framerate,
 *   with images and aliases spinning out of
 *   control...) */
static const unsigned supported_framerates[] = {
   30,
   50,
   60,
   72,
   75,
   90,
   100,
   119,
   120,
   144,
   155,
   160,
   165,
   180,
   200,
   240,
   244,
   300,
   320,
   360,
   /* (...and the rest of what the option offers) */
   380,
   400,
   420,
   440,
   460,
   480,
   500,
   520,
   540,
   560,
   580,
   600
};
#define NUM_SUPPORTED_FRAMERATES (sizeof(supported_framerates) / sizeof(supported_framerates[0]))

static unsigned sanitise_framerate(float target)
{
   unsigned target_int = (unsigned)(target + 0.5f);
   unsigned i = 1;

   if (target_int <= supported_framerates[0])
      return supported_framerates[0];

   if (target_int >= supported_framerates[NUM_SUPPORTED_FRAMERATES - 1])
      return supported_framerates[NUM_SUPPORTED_FRAMERATES - 1];

   while (i < NUM_SUPPORTED_FRAMERATES)
   {
      if (supported_framerates[i] > target_int)
         break;

      i++;
   }

   if ((supported_framerates[i] - target_int) <=
         (target_int - supported_framerates[i - 1]))
      return supported_framerates[i];

   return supported_framerates[i - 1];
}

bool initial_resolution_set = false;

/* The GET_TARGET_SAMPLE_RATE environment call may be absent from older
 * libretro.h headers; define it defensively so the build never depends on the
 * synced header carrying it. */
#ifndef RETRO_ENVIRONMENT_GET_TARGET_SAMPLE_RATE
#define RETRO_ENVIRONMENT_GET_TARGET_SAMPLE_RATE (81 | RETRO_ENVIRONMENT_EXPERIMENTAL)
#endif

/* Snap an arbitrary host rate to the nearest rate the option exposes. */
static int vq2_nearest_supported_rate(unsigned host_rate)
{
   if      (host_rate <= (32000u + 44100u) / 2) return 32000;
   else if (host_rate <= (44100u + 48000u) / 2) return 44100;
   else if (host_rate <= (48000u + 96000u) / 2) return 48000;
   return 96000;
}

/* Resolve the "Sound Samplerate (Hint)" core option to a concrete rate.
 * "auto" asks the frontend for its target rate via
 * RETRO_ENVIRONMENT_GET_TARGET_SAMPLE_RATE and snaps to the nearest supported
 * value (falling back to 44100 if the frontend doesn't implement the call);
 * otherwise the literal "32000".."96000" is used. Resolved once at startup
 * before the audio subsystem and the AV info are queried, so a change only
 * takes effect on the next core load. */
static void update_audio_samplerate(void)
{
   struct retro_variable var;
   int chosen = AUDIO_SAMPLE_RATE;

   var.key   = "vitaquakeii_sound_samplerate";
   var.value = NULL;

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp(var.value, "auto"))
      {
         unsigned host_rate = 0;
         if (environ_cb(RETRO_ENVIRONMENT_GET_TARGET_SAMPLE_RATE, &host_rate)
               && host_rate > 0)
            chosen = vq2_nearest_supported_rate(host_rate);
         else
            chosen = AUDIO_SAMPLE_RATE;  /* frontend can't tell us; safe default */
      }
      else
         chosen = atoi(var.value);  /* "32000".."96000" */
   }

   audio_sample_rate = chosen;
}

/* The software renderer's tables stop at 1920x1200, and it cannot
 * handle aspect ratios below 4/3.  Called wherever software drawing is
 * settled on, a hardware renderer that could not be had included. */
static void clamp_software_resolution(void)
{
   bool invalid_resolution = false;

   if ((scr_width == 1280) &&
         (scr_height == 1024))
   {
      /* Fall back to nearest 4:3 resolution */
      scr_width  = 1024;
      scr_height = 768;
      invalid_resolution = true;
   }
   else if ((scr_width > 1920) ||
         (scr_height > 1200))
   {
      /* Fall back to highest supported resolution */
      scr_width  = 1920;
      scr_height = 1200;
      invalid_resolution = true;
   }

   if (invalid_resolution)
   {
      scr_aspect = (float)scr_width / (float)scr_height;
      if (log_cb)
         log_cb(RETRO_LOG_WARN,
               "Specified resolution unsupported by software renderer - falling back to %i x %i.\n",
               scr_width, scr_height);
   }
}

/* The game's own Options menu turns running by default on or off: the
 * variable is set and the frontend's option with it, where the frontend
 * takes that (elsewhere the menu's choice holds until the options are next
 * read). */
void Sys_SetAutoRun (int on)
{
   struct retro_variable var;

   Cvar_SetValue ("cl_run", on ? 1 : 0);
   var.key   = "vitaquakeii_cl_run";
   var.value = on ? "enabled" : "disabled";
   environ_cb (RETRO_ENVIRONMENT_SET_VARIABLE, &var);
}

static void update_variables(bool startup)
{
   struct retro_variable var;
#ifdef HAVE_REF_GL
   struct retro_core_option_display option_display;
#endif

   var.key = "vitaquakeii_framerate";
   var.value = NULL;

   if (startup)
   {
      /* Resolve the output sample rate before the audio subsystem and AV info
       * are set up, so dma.speed / s_khz / timing.sample_rate all agree. */
      update_audio_samplerate();

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var))
      {
         if (!strcmp(var.value, "auto"))
         {
            float target_framerate = 0.0f;
            if (!environ_cb(RETRO_ENVIRONMENT_GET_TARGET_REFRESH_RATE,
                     &target_framerate))
               target_framerate = 60.0f;

            framerate = sanitise_framerate(target_framerate);
         }
         else
            framerate = atoi(var.value);
      }
      else
         framerate    = 60;

      /* (any of the rates the option offers, to several hundred a second:
       * the clock takes each frame's exact share of a second, and the
       * client sends its moves no shorter than they work at, see
       * CL_SendCmd) */
      if (framerate < (int)supported_framerates[0]
            || framerate > (int)supported_framerates[NUM_SUPPORTED_FRAMERATES - 1])
         framerate = 60;

      /* Software-renderer truecolor sky toggle (default on; no effect on GL
       * or on skies that ship only as 8-bit PCX). */
      var.key = "vitaquakeii_sw_truecolor_sky";
      var.value = NULL;
      sw_truecolor_sky_enabled =
         (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
          && !strcmp(var.value, "disabled")) ? 0 : 1;

      /* Software-renderer colored lighting toggle (default on; no effect on
       * GL). When off, the renderer uses the monochrome lightmap path. */
      var.key = "vitaquakeii_sw_colored_lighting";
      var.value = NULL;
      sw_colored_lighting_enabled =
         (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
          && !strcmp(var.value, "disabled")) ? 0 : 1;

#ifdef HAVE_REF_GL
      var.key = "vitaquakeii_renderer";
      var.value = NULL;

      enable_opengl = !environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) || !var.value
            || strcmp(var.value, "software") != 0;
      if (var.value)
         snprintf(renderer_option, sizeof(renderer_option), "%s", var.value);

      var.key = "vitaquakeii_gl_modulate";
      var.value = NULL;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         libretro_gl_modulate = atof(var.value);

         if (libretro_gl_modulate > 5.0f)
            libretro_gl_modulate = 5.0f;
         if (libretro_gl_modulate < 1.0f)
            libretro_gl_modulate = 1.0f;
      }

      /* Hide irrelevant options */
      option_display.visible = false;

      if (enable_opengl)
      {
         option_display.key = "vitaquakeii_sw_dithered_filtering";
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
      }
      else
      {
         option_display.key = "vitaquakeii_gl_modulate";
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);

         option_display.key = "vitaquakeii_gl_texture_filtering";
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);

         option_display.key = "vitaquakeii_gl_shadows";
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);

         option_display.key = "vitaquakeii_gl_xflip";
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);

         option_display.key = "vitaquakeii_gl_hud_scale";
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
      }
#endif
      var.key = "vitaquakeii_resolution";
      var.value = NULL;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && !initial_resolution_set)
      {
         char *pch;
         char str[100];
         snprintf(str, sizeof(str), "%s", var.value);

         pch = strtok(str, "x");
         if (pch)
            scr_width = strtoul(pch, NULL, 0);
         pch = strtok(NULL, "x");
         if (pch)
            scr_height = strtoul(pch, NULL, 0);

         if (!enable_opengl)
            clamp_software_resolution();

         scr_aspect = (float)scr_width / (float)scr_height;

         if (log_cb)
            log_cb(RETRO_LOG_INFO, "Got size: %i x %i.\n", scr_width, scr_height);

         initial_resolution_set = true;
      }
   }

   var.key = "vitaquakeii_invert_y_axis";
   var.value = NULL;

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (strcmp(var.value, "disabled") == 0)
         invert_y_axis = 1;
      else
         invert_y_axis = -1;
   }

   var.key = "vitaquakeii_analog_deadzone";
   var.value = NULL;
   analog_deadzone = (int)(0.15f * ANALOG_RANGE);

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      analog_deadzone = (int)(atoi(var.value) * 0.01f * ANALOG_RANGE);

   var.key = "vitaquakeii_cdaudio_enabled";
   var.value = NULL;
   cdaudio_enabled = true;

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      if (strcmp(var.value, "disabled") == 0)
         cdaudio_enabled = false;

   if (!cdaudio_enabled && CDAudio_Playing())
      CDAudio_Stop();

   /* We need Qcommon_Init to be executed to be able to set Cvars */
   if (!startup)
   {
#ifdef HAVE_REF_GL
      float libretro_hud_scale_prev;
#endif
      var.key = "vitaquakeii_rumble";
      var.value = NULL;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (strcmp(var.value, "disabled") == 0)
            Cvar_SetValue( "pstv_rumble", 0 );
         else
            Cvar_SetValue( "pstv_rumble", 1 );
      }

      var.key = "vitaquakeii_cl_run";
      var.value = NULL;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (strcmp(var.value, "disabled") == 0)
            Cvar_SetValue( "cl_run", 0 );
         else
            Cvar_SetValue( "cl_run", 1 );
      }

      var.key = "vitaquakeii_aimfix";
      var.value = NULL;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (strcmp(var.value, "disabled") == 0)
            Cvar_SetValue( "aimfix", 0 );
         else
            Cvar_SetValue( "aimfix", 1 );
      }

      var.key = "vitaquakeii_mouse_sensitivity";
      var.value = NULL;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         float mouse_sensitivity = atof(var.value);
         Cvar_SetValue( "sensitivity", mouse_sensitivity );
      }

      var.key = "vitaquakeii_sw_dithered_filtering";
      var.value = NULL;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value && sw_texfilt)
      {
         if (strcmp(var.value, "enabled") == 0)
            Cvar_SetValue( "sw_texfilt", 1 );
         else
            Cvar_SetValue( "sw_texfilt", 0);
      }

#ifdef HAVE_REF_GL
      var.key = "vitaquakeii_gl_texture_filtering";
      var.value = NULL;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (strcmp(var.value, "nearest") == 0)
            Cvar_Set( "gl_texturemode", "GL_NEAREST" );
         else if (strcmp(var.value, "linear") == 0)
            Cvar_Set( "gl_texturemode", "GL_LINEAR" );
         else if (strcmp(var.value, "linear_hq") == 0)
            Cvar_Set( "gl_texturemode", "GL_LINEAR_MIPMAP_LINEAR" );
         else
            Cvar_Set( "gl_texturemode", "GL_NEAREST_MIPMAP_LINEAR" );
      }

      var.key = "vitaquakeii_gl_xflip";
      var.value = NULL;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (strcmp(var.value, "disabled") == 0)
            Cvar_SetValue( "gl_xflip", 0 );
         else
            Cvar_SetValue( "gl_xflip", 1 );
      }

      var.key = "vitaquakeii_gl_hud_scale";
      var.value = NULL;
      libretro_hud_scale_prev = libretro_hud_scale;
      libretro_hud_scale = 0.5f;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         libretro_hud_scale = atof(var.value);

         if (libretro_hud_scale > 1.0f)
            libretro_hud_scale = 1.0f;
         if (libretro_hud_scale < 0.0f)
            libretro_hud_scale = 0.0f;
      }

      /* TODO/FIXME: The menu does not at present
       * support dynamic scaling (multiple values
       * are set upon menu initialisation instead
       * of while drawing the elements). This is
       * tedious to fix, so in the meantime we
       * will simply close the menu if it is currently
       * open and the scale has changed */
      if ((libretro_hud_scale != libretro_hud_scale_prev) &&
            (m_menudepth > 0))
         M_ForceMenuOff();
#endif

      var.key = "vitaquakeii_xhair";
      var.value = NULL;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (strcmp(var.value, "disabled") == 0)
            Cvar_SetValue( "crosshair", 0 );
         else if (strcmp(var.value, "dot") == 0)
            Cvar_SetValue( "crosshair", 2 );
         else if (strcmp(var.value, "angle") == 0)
            Cvar_SetValue( "crosshair", 3 );
         else
            Cvar_SetValue( "crosshair", 1 );
      }

#ifdef HAVE_REF_GL
      var.key = "vitaquakeii_gl_shadows";
      var.value = NULL;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value && !is_soft_render)
      {
         if (strcmp(var.value, "disabled") == 0)
            Cvar_SetValue( "gl_shadows", 0 );
         else
            Cvar_SetValue( "gl_shadows", 1 );
      }
#endif

      var.key = "vitaquakeii_hand";
      var.value = NULL;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (strcmp(var.value, "right") == 0)
            Cvar_SetValue( "hand", 0 );
         else if (strcmp(var.value, "left") == 0)
            Cvar_SetValue( "hand", 1 );
         else if (strcmp(var.value, "center") == 0)
            Cvar_SetValue( "hand", 2 );
         else
            Cvar_SetValue( "hand", 3 );
      }

      var.key = "vitaquakeii_cin_force43";
      var.value = NULL;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (strcmp(var.value, "disabled") == 0)
            Cvar_SetValue( "cin_force43", 0 );
         else
            Cvar_SetValue( "cin_force43", 1 );
      }
   }

   update_kb_mapping();
}

void retro_init(void)
{
   size_t i;

   shutdown_core = false;
   in_retro_deinit = false;

   if (environ_cb(RETRO_ENVIRONMENT_GET_INPUT_BITMASKS, NULL))
      libretro_supports_bitmasks = true;

   /* (a frontend that knows of these says which states are never loaded by
    * another run of the core: nothing is held for one, and there is nothing
    * to let go) */
   {
      struct retro_savestate_lifetime lifetime;
      lifetime.version = RETRO_SAVESTATE_LIFETIME_VERSION;
      lifetime.release = state_release;
      environ_cb(RETRO_ENVIRONMENT_SET_SAVESTATE_LIFETIME, &lifetime);
   }

   /* Build keyboard key hash map */
   for (i = 0; i < INPUT_KB_KEYS_LEN; i++)
      RHMAP_SET_STR(input_kb_keys_hash_map, input_kb_keys[i].id_str, &input_kb_keys[i]);
}

void retro_deinit(void)
{
   in_retro_deinit = true;

   /* (nor is there anything to end where no game was started: a content
    * that was refused) */
   if (!shutdown_core && !first_boot)
      CL_Quit_f();

#ifdef HAVE_REF_GL
   GLimp_DeinitGL();
#endif

   CDAudio_Shutdown();

   /* (the frontend may be one that has the core for good: the next game,
    * another of those in here perhaps, starts from nothing) */
   Qcommon_Shutdown();
   /* (...and its renderer has no textures of this one's to bring back) */
   first_reset          = true;
   context_needs_reinit = true;

   libretro_supports_bitmasks = false;

   RHMAP_FREE(input_kb_keys_hash_map);

   /* Re-arm engine initialisation. first_boot is a file-scope initialiser
    * that runs once per process; on a statically linked frontend it would
    * otherwise stay false after the first session, causing a subsequent
    * retro_load_game() to skip Qcommon_Init() and run on torn-down state. */
   first_boot = true;
   /* (the resolution that is asked for by then) */
   initial_resolution_set = false;
   /* (nor is what this one's client and server still had for each other
    * the next one's) */
   memset(loopbacks, 0, sizeof(loopbacks));
   net_loop_sent = 0;
   Disc_Unmount();

   /* Reset the deterministic frame clock so the next load starts curtime from
    * zero instead of carrying the previous session's elapsed time. */
   curtime = 0;
   ahead_frames       = 0;
   options_again      = false;
   frame_ms_carry     = 0;
   audio_frames_carry = 0;

   /* Reset software-present state for a clean re-load. */
   sw_present_target = NULL;
   sw_present_active = 0;
   sw_have_presented = false;
}

unsigned retro_api_version(void)
{
   return RETRO_API_VERSION;
}

void retro_get_system_info(struct retro_system_info *info)
{
   memset(info, 0, sizeof(*info));
   info->library_name     = "vitaQuakeII";
   info->library_version  = "v2.3" ;
   info->need_fullpath    = true;
   info->valid_extensions = "pak|iso|img|bin|cue|ccd|zip"
#ifdef HAVE_RAR
      "|rar"
#endif
#ifdef HAVE_7ZIP
      "|7z"
#endif
      ;
   /* (an archive is the game's directory, or its disc: disc.c) */
   info->block_extract    = true;
}

void retro_get_system_av_info(struct retro_system_av_info *info)
{
   info->timing.fps            = framerate;
   info->timing.sample_rate    = audio_sample_rate;

   info->geometry.base_width   = scr_width;
   info->geometry.base_height  = scr_height;
   info->geometry.max_width    = scr_width;
   info->geometry.max_height   = scr_height;
   info->geometry.aspect_ratio = scr_aspect;
}

static struct retro_vfs_interface_info vfs_iface_info;

void retro_set_environment(retro_environment_t cb)
{
   bool option_categories_supported;
   struct retro_log_callback log;

   static const struct retro_controller_description port_1[] = {
      { "Analog Gamepad",   RETRO_DEVICE_JOYPAD },
      { "Keyboard + Mouse", RETRO_DEVICE_KEYBOARD },
   };
   static const struct retro_controller_info ports[] = {
      { port_1, 2 },
      { 0 },
   };

   environ_cb = cb;

   initialise_kb_mapping_opts();
   libretro_set_core_options(environ_cb,
         &option_categories_supported);

   if(environ_cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &log))
      log_cb = log.log;
   else
      log_cb = NULL;

   /* Request VFS interface v3 (the highest we use). filestream needs v2,
    * but directory enumeration (dirent) and path/mkdir need v3. Requesting
    * a lower version left dirent and path on the local fallback while file
    * streams used the frontend VFS, so save writers and the savegame
    * directory wipe/enumeration operated on different filesystem views. */
   vfs_iface_info.required_interface_version = 3;
   vfs_iface_info.iface                      = NULL;

   if (!environ_cb(RETRO_ENVIRONMENT_GET_VFS_INTERFACE, &vfs_iface_info))
      vfs_iface_info.iface                   = NULL;
   else
   {
      filestream_vfs_init(&vfs_iface_info);
      dirent_vfs_init(&vfs_iface_info);
      path_vfs_init(&vfs_iface_info);
   }

   environ_cb(RETRO_ENVIRONMENT_SET_CONTROLLER_INFO, (void*)ports);
}

void retro_reset(void)
{
}

void retro_set_rumble_strong(void)
{
   uint16_t strength_strong = 0xffff;
   if (!rumble.set_rumble_state)
      return;

   rumble.set_rumble_state(0, RETRO_RUMBLE_STRONG, strength_strong);
}

void retro_unset_rumble_strong(void)
{
   if (!rumble.set_rumble_state)
      return;

   rumble.set_rumble_state(0, RETRO_RUMBLE_STRONG, 0);
}

void retro_set_audio_sample(retro_audio_sample_t cb)
{
   audio_cb = cb;
}

void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb)
{
   audio_batch_cb = cb;
}

void retro_set_input_poll(retro_input_poll_t cb)
{
   poll_cb = cb;
}

void retro_set_input_state(retro_input_state_t cb)
{
   input_cb = cb;
}

void retro_set_video_refresh(retro_video_refresh_t cb)
{
   video_cb = cb;
}

static enum retro_pixel_format fmt;

bool retro_load_game(const struct retro_game_info *info)
{
   int i;
   char path_lower[1024];

   Link_Init(environ_cb);
   char parent_dir[1024];
   bool use_external_savedir = false;
   bool on_disc;
   const char *base_save_dir = NULL;

   fmt = RETRO_PIXEL_FORMAT_XRGB8888;

   unsigned game_module = 0;

   path_lower[0] = '\0';
   parent_dir[0] = '\0';

   if (!info || !info->path)
      return false;

   environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, input_desc);

   if (environ_cb(RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE, &rumble))
      log_cb(RETRO_LOG_INFO, "Rumble environment supported.\n");
   else
      log_cb(RETRO_LOG_INFO, "Rumble environment not supported.\n");

   {
      bool can_dupe     = false;
      libretro_can_dupe = environ_cb(RETRO_ENVIRONMENT_GET_CAN_DUPE, &can_dupe)
            && can_dupe;
   }

   update_variables(true);

   if (enable_opengl && !environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &fmt))
   {
      if (log_cb)
         log_cb(RETRO_LOG_INFO, "XRGB8888 is not supported.\n");
      return false;
   }

   /* (the game before this one may have had another) */
   is_soft_render = false;
#ifdef HAVE_RHI
   hw_backend     = NULL;
   rhi_uninstall();
#endif
   if (!enable_opengl
#ifdef HAVE_REF_GL
         || !initialize_hw_renderer()
#endif
      )
   {
      if (log_cb)
         log_cb(RETRO_LOG_INFO, "vitaQuakeII: using software renderer.\n");

      fmt = RETRO_PIXEL_FORMAT_RGB565;
      if (!environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &fmt))
      {
         if (log_cb)
            log_cb(RETRO_LOG_INFO, "RGB565 is not supported.\n");
         return false;
      }
      else
      {
         if (log_cb)
            log_cb(RETRO_LOG_INFO, "RGB565 is supported.\n");
      }
      is_soft_render = true;
      clamp_software_resolution();
   }
   else
   {
      if (log_cb)
      {
#ifdef HAVE_RHI
         if (hw_backend)
            log_cb(RETRO_LOG_INFO, "vitaQuakeII: using the %s renderer.\n", hw_backend->name);
         else
#endif
            log_cb(RETRO_LOG_INFO, "vitaQuakeII: using OpenGL renderer.\n");
      }
   }

   sprintf(path_lower, "%s", info->path);

   for (i=0; path_lower[i]; ++i)
      path_lower[i] = tolower(path_lower[i]);

   extract_directory(g_rom_dir, info->path, sizeof(g_rom_dir));
   boot_game_module = game_module_for_content(info->path, g_rom_dir);

   /* (all that is written by a game on a disc is written to the disk) */
   on_disc = Disc_IsImage(info->path);
   if (on_disc)
   {
      if (!Disc_Mount(info->path, &vfs_iface_info, log_cb))
         return told_why("Error: no Quake II, Heretic II or Soldier of Fortune"
               " in this disc image or archive (the log has more)", 3);
      strlcpy(path_lower, Disc_Pack(), sizeof(path_lower));
      extract_directory(g_rom_dir, Disc_Pack(), sizeof(g_rom_dir));
      boot_game_module = game_module_for_content(Disc_Pack(), g_rom_dir);
   }

   /* Get CD audio directory */
   fill_pathname_join(g_music_dir, g_rom_dir, "music", sizeof(g_music_dir));

   if (environ_cb(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &base_save_dir) && base_save_dir)
   {
      if (!string_is_empty(base_save_dir))
      {
         /* Get game 'name' (i.e. subdirectory) */
         const char *game_name = path_basename(g_rom_dir);

         /* (Heretic II's saves have the name of its directory, which is
          * Soldier of Fortune's too) */
         if (boot_game_module == GAME_MODULE_SOF)
            game_name = "sof";

         /* > Build final save path */
         fill_pathname_join(g_save_dir, base_save_dir, game_name, sizeof(g_save_dir));
         use_external_savedir = true;

         /* > Create save directory, if required */
         if (!path_is_directory(g_save_dir))
            use_external_savedir = path_mkdir(g_save_dir);
      }
   }

   /* > Final check: is the save directory the same as the 'rom' directory?
    *   (i.e. ensure logical behaviour if user has set a bizarre save path...) */
   use_external_savedir = use_external_savedir && (strcmp(g_save_dir, g_rom_dir) != 0);

   /* If we are not using an external save directory,
    * then set g_save_dir to an empty string (rom directory
    * will be used by default) */
   if (!use_external_savedir)
      g_save_dir[0] = '\0';
   if (on_disc)
   {
      if (!use_external_savedir)
      {
         fill_pathname_join(g_save_dir, Disc_Beside(), boot_game_module == GAME_MODULE_SOF ? "sof"
               : path_basename(g_rom_dir), sizeof(g_save_dir));
         if (!path_is_directory(g_save_dir) && !path_mkdir(g_save_dir))
            g_save_dir[0] = '\0';
      }
      Disc_SetHome(g_save_dir);
   }

   /* The content's directory names the game: a mission pack's
    * directory takes that pack's module, and anything else has to be
    * the base game's. */
   game_module      = boot_game_module;

   /* (Heretic II and Soldier of Fortune push their buttons and levers
    * with the pad's A) */
   for (i = 0; input_desc[i].description; i++)
   {
      if (input_desc[i].device == RETRO_DEVICE_JOYPAD && input_desc[i].id == RETRO_DEVICE_ID_JOYPAD_A)
         input_desc[i].description = (game_is(GAME_MODULE_HERETIC2) || game_is(GAME_MODULE_SOF)) ? "Push / Menu Select" : "Menu Select";
      if (input_desc[i].device == RETRO_DEVICE_JOYPAD && input_desc[i].id == RETRO_DEVICE_ID_JOYPAD_R3)
         input_desc[i].description = game_is(GAME_MODULE_SOF) ? "Drop Weapon" : "Drop Inventory Item";
      if (input_desc[i].device == RETRO_DEVICE_JOYPAD && input_desc[i].id == RETRO_DEVICE_ID_JOYPAD_UP)
         input_desc[i].description = game_is(GAME_MODULE_SOF) ? "Previous Item / Scope Zoom In" : "Menu Up";
      if (input_desc[i].device == RETRO_DEVICE_JOYPAD && input_desc[i].id == RETRO_DEVICE_ID_JOYPAD_DOWN)
         input_desc[i].description = game_is(GAME_MODULE_SOF) ? "Next Item / Scope Zoom Out" : "Menu Down";
   }
   environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, input_desc);
   if (game_module == 0 && !strstr(path_lower, game_modules[0].dir))
   {
      Disc_Unmount();
      return told_why("Error: Quake II game files required"
            " (baseq2, rogue, xatrix, zaero, ctf, or the base of Heretic II or Soldier of Fortune)", 3);
   }

   /* Quake II base directory is the *parent*
    * of the game directory */
   extract_directory(parent_dir, g_rom_dir, sizeof(parent_dir));
   strlcpy(g_rom_dir, parent_dir, sizeof(g_rom_dir));

   /* Negotiate float audio output once, now that the game is loaded and the
    * audio path is up. If the frontend supports it we commit to float for
    * this game's lifetime; otherwise the int16 path is used unchanged.
    * (Contract: do this once per loaded game, never mix formats.) */
   use_float_output     = 0;
   audio_batch_cb_float = NULL;
   {
      struct retro_audio_sample_float_callback fcb;
      fcb.batch = NULL;
      if (environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_SAMPLE_BATCH_FLOAT, &fcb)
            && fcb.batch)
      {
         audio_batch_cb_float = fcb.batch;
         use_float_output     = 1;
      }
   }
   return true;
}

/* Acquire the frontend's software framebuffer for this frame so SWimp_EndFrame
 * can render straight into it (avoiding the tex_buffer -> frontend copy). Only
 * used when the frontend can duplicate frames: on frames where the renderer is
 * skipped (e.g. cls.disable_screen during level loads) we re-present the
 * previous frame with a NULL video_cb rather than leaving the frontend buffer
 * undefined. When duplication is unavailable sw_present_target stays NULL and
 * retro_run_video keeps the original copy-based path. */
static void sw_acquire_framebuffer(void)
{
   struct retro_framebuffer fb = {0};

   sw_present_target = NULL;
   sw_present_active = 0;

   if (!is_soft_render || !libretro_can_dupe
         || sw_fb_status == SW_FB_UNSUPPORTED
         || fmt != RETRO_PIXEL_FORMAT_RGB565)
      return;

   fb.width        = scr_width;
   fb.height       = scr_height;
   fb.access_flags = RETRO_MEMORY_ACCESS_WRITE;

   if (environ_cb(RETRO_ENVIRONMENT_GET_CURRENT_SOFTWARE_FRAMEBUFFER, &fb))
   {
      if (sw_fb_status == SW_FB_UNKNOWN)
      {
         sw_fb_status = SW_FB_SUPPORTED;
         LOG_FILE(
               "vitaQuakeII: software framebuffer acquired from frontend.\n");
      }
      sw_present_target = fb.data;
      sw_present_pitch  = fb.pitch;
   }
   else if (sw_fb_status == SW_FB_UNKNOWN)
      sw_fb_status = SW_FB_UNSUPPORTED;
}

extern qboolean scr_skip_frame;
extern qboolean scr_pass_frame;
extern qboolean scr_frame_drawn;

static void retro_run_video(void)
{
   if (scr_skip_frame && !scr_frame_drawn)
   {
      /* nothing was drawn for a frame the frontend drops: the one before
       * stands (anything else the renderer was given is still sent on) */
#ifdef HAVE_RHI
      unsigned width, height;
      if (hw_backend)
         rhi_frame_end(&width, &height);
#endif
#ifdef HAVE_OPENGL
      if (!is_soft_render && !libretro_shared_context
#ifdef HAVE_RHI
            && !hw_backend
#endif
         )
         core_gl_unbind();
#endif
      video_cb(NULL, scr_width, scr_height, 0);
      return;
   }
   if (is_soft_render)
   {
      if (sw_present_target)
      {
         /* SWimp_EndFrame rendered straight into the frontend buffer. If the
          * frame was skipped (renderer not run) duplicate the previous one. */
         if (sw_present_active)
         {
            video_cb(sw_present_target, scr_width, scr_height, sw_present_pitch);
            sw_have_presented = true;
         }
         else if (sw_have_presented)
            video_cb(NULL, scr_width, scr_height, sw_present_pitch);
         else
            video_cb(tex_buffer, scr_width, scr_height, scr_width << 1);
         return;
      }

      /* No direct target this frame (duplication unavailable, or probe
       * pending): keep the original copy-into-frontend-FB fast path. */
      if (sw_fb_status != SW_FB_UNSUPPORTED)
      {
         struct retro_framebuffer fb = {0};
         fb.width         = scr_width;
         fb.height        = scr_height;
         fb.access_flags  = RETRO_MEMORY_ACCESS_WRITE;

         if (environ_cb(RETRO_ENVIRONMENT_GET_CURRENT_SOFTWARE_FRAMEBUFFER, &fb)
               && fmt == RETRO_PIXEL_FORMAT_RGB565)
         {
            if (sw_fb_status == SW_FB_UNKNOWN)
            {
               sw_fb_status = SW_FB_SUPPORTED;
               LOG_FILE(
                     "vitaQuakeII: software framebuffer acquired from frontend.\n");
            }

            memcpy(fb.data, tex_buffer, (size_t)scr_height * fb.pitch);
            video_cb(fb.data, scr_width, scr_height, fb.pitch);
            return;
         }

         /* First probe failed - stop asking */
         if (sw_fb_status == SW_FB_UNKNOWN)
            sw_fb_status = SW_FB_UNSUPPORTED;
      }

      video_cb(tex_buffer, scr_width, scr_height, scr_width << 1);
   }
   else
   {
#ifdef HAVE_RHI
      if (hw_backend)
      {
         /* the size drawn at: the option's, or what the frontend's
          * upscaler asked for */
         unsigned width, height;
         static bool resolution_hidden;
         if (rhi_frame_end(&width, &height))
            video_cb(RETRO_HW_FRAME_BUFFER_VALID, width, height, 0);
         else
            video_cb(NULL, scr_width, scr_height, 0);
         /* (...and while it does, the option says nothing: hidden) */
         if (rhi_upscaling() != resolution_hidden)
         {
            struct retro_core_option_display option_display;
            resolution_hidden      = rhi_upscaling();
            option_display.key     = "vitaquakeii_resolution";
            option_display.visible = !resolution_hidden;
            environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
         }
         return;
      }
#endif
#ifdef HAVE_OPENGL
      if (!libretro_shared_context)
         core_gl_unbind();
      video_cb(RETRO_HW_FRAME_BUFFER_VALID, scr_width, scr_height, 0);
#endif
   }
}

void retro_run(void)
{
   bool updated = false;
   int av_enable = 0;
   bool av_known;
   /* (the game has quit, or ended on an error: the frontend has been asked
    * to shut the core down, and until it does nothing more of it is run) */
   if (shutdown_core)
   {
      if (libretro_can_dupe)
         video_cb(NULL, scr_width, scr_height, 0);
      return;
   }
   /* a frame the frontend will not show (fast-forward's frame skip, run-ahead's
    * frames before the last) is run and not drawn */
   av_known       = environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &av_enable);
   scr_skip_frame = libretro_can_dupe && av_known
      && !(av_enable & RETRO_AV_ENABLE_VIDEO);
#ifdef HAVE_RHI
   /* ...nor is one the GPU has no room for: it would be waited for, and
    * the frame is run, heard and not drawn instead */
   if (hw_backend && libretro_can_dupe && !rhi_frame_ready())
      scr_skip_frame = true;
#endif
   scr_frame_drawn = false;
   {
      enum retro_execution_phase phase = RETRO_EXECUTION_PHASE_RETAINED;
      if (!environ_cb(RETRO_ENVIRONMENT_GET_EXECUTION_PHASE, &phase))
         phase = RETRO_EXECUTION_PHASE_RETAINED;
      Com_SetAhead(phase == RETRO_EXECUTION_PHASE_SPECULATIVE && !first_boot);
      /* (while the frontend runs ahead, one of a few frames is heard) */
      if (phase == RETRO_EXECUTION_PHASE_SPECULATIVE)
         ahead_frames = 2;
      else if (ahead_frames)
         ahead_frames--;
      scr_pass_frame = ahead_frames != 0;
      s_streams_held = ahead_frames && av_known && !(av_enable & RETRO_AV_ENABLE_AUDIO);
   }
#ifdef HAVE_RHI
   if (hw_backend)
      rhi_frame_begin(scr_width, scr_height, 1000.0f / (float)framerate);
#endif
#ifdef HAVE_OPENGL
   if (!is_soft_render
#ifdef HAVE_RHI
         && !hw_backend
#endif
      )
   {
      if (!libretro_shared_context)
         core_gl_bind();
      qglBindFramebuffer(CORE_GL_FRAMEBUFFER, hw_render.get_current_framebuffer());
      qglEnable(GL_TEXTURE_2D);
   }
#endif
   if (first_boot)
   {
      const char *argv[32];
      const char *empty_string = "";

      argv[0] = empty_string;
      int argc = 1;
      if (boot_game_module)
      {
         argc    = 4;
         argv[1] = "+set";
         argv[2] = "game";
         argv[3] = game_modules[boot_game_module].dir;
         if (game_is(GAME_MODULE_SOF))
         {
            argv[argc++] = "+set";
            argv[argc++] = "sof";
            argv[argc++] = "1";
         }
         /* (Heretic II is seen from behind its player, Corvus) */
         if (game_is(GAME_MODULE_HERETIC2))
         {
            argv[argc++] = "+set";
            argv[argc++] = "heretic2";
            argv[argc++] = "1";
            argv[argc++] = "+set";
            argv[argc++] = "cl_thirdperson";
            argv[argc++] = "1";
            argv[argc++] = "+set";
            argv[argc++] = "skin";
            argv[argc++] = "male/Corvus";
         }
      }
      Qcommon_Init(argc, (char**)argv);
      /* (a start that ended on a fatal error - no palette, say - has
       * left the game half made: none of it is run) */
      if (shutdown_core)
      {
         first_boot = false;
         if (libretro_can_dupe)
            video_cb(NULL, scr_width, scr_height, 0);
         return;
      }
      if (is_soft_render)
         Cvar_Set( "vid_ref", "soft" );
      update_variables(false);
      set_input_binds();
      first_boot = false;
   }

   if (rumble_tick != 0)
      if (curtime - rumble_tick > 500)
         IN_StopRumble(); /* 0.5 sec */

   if ((environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &updated) && updated)
         || options_again)
   {
      options_again = false;
      update_variables(false);
   }

   /* Offer SWimp_EndFrame a frontend framebuffer to render directly into,
    * removing a full-frame copy in retro_run_video. No-op unless the frontend
    * supports both software framebuffers and frame duplication. */
   if (!scr_skip_frame)
      sw_acquire_framebuffer();
   else
   {
      sw_present_target = NULL;
      sw_present_active = 0;
   }

   /* advance the deterministic frame clock (see its definition) by one
    * frame before simulating it: 1000 / framerate ms, what that leaves
    * over carried on, so the frames come to a second exactly (16, 17, 17
    * at 60). The clock is what the cinematics' sound is fed by: it has
    * to keep the output's time. */
   {
      unsigned total = 1000 + frame_ms_carry;
      unsigned msec  = total / (unsigned)framerate;
      frame_ms_carry = total % (unsigned)framerate;
      if (msec < 1)
         msec = 1;
      /* (one that shows again what there is shows it as it was) */
      if (!Com_AheadShows ())
         curtime += (int)msec;
      /* the link bus is told where the frame stands before any of it runs,
       * and a connection in the making gets its turns within the frame */
      if (Link_FrameBegin (framerate, CL_LinkConnecting () || SV_LinkConnecting () || Link_Courting ()))
      {
         int lost = Link_Lost ();
         SV_LinkLost (lost);
         CL_LinkLost (lost);
         Qcommon_Frame ((int)msec);
         if (!shutdown_core)
         {
            unsigned talk = Link_Traffic () + net_loop_sent;
            int quiet = 0;
            /* (a packet out is answered two turns on) */
            /* (one that is run ahead of a menu or a level that starts is
             * not run: what comes over the link is for the next) */
            while (quiet < 4 && !Com_AheadShows () && Link_Step ())
            {
               Link_Turn ();
               if (talk == Link_Traffic () + net_loop_sent)
                  quiet++;
               else
                  quiet = 0;
               talk = Link_Traffic () + net_loop_sent;
            }
         }
         Link_FrameEnd ();
      }
      else
         Qcommon_Frame ((int)msec);
   }

   if (shutdown_core)
      return;
   /* (the frame's sound before its picture: the frontend may hold the
    * picture until the display takes it) */
   audio_callback();
   retro_run_video();
}

void retro_unload_game(void)
{
   Link_Unload();

   sw_fb_status = SW_FB_UNKNOWN;

   /* Drop the float-output negotiation; the frontend's batch pointer is only
    * valid until here, and the next game re-negotiates. */
   use_float_output     = 0;
   audio_batch_cb_float = NULL;
}

unsigned retro_get_region(void)
{
   return RETRO_REGION_NTSC;
}

bool retro_load_game_special(unsigned type, const struct retro_game_info *info, size_t num)
{
   (void)type;
   (void)info;
   (void)num;
   return false;
}

/* What a state is for (qcommon/savestate.c has what is in one). One for
 * another core beside this, which would load it frame after frame, there is
 * none: @known is false */
static ss_use_t state_use(bool *known)
{
   int context = RETRO_SAVESTATE_CONTEXT_NORMAL;

   if (!environ_cb(RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT, &context))
      context = RETRO_SAVESTATE_CONTEXT_NORMAL;
   *known = context != RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_BINARY
      && context != RETRO_SAVESTATE_CONTEXT_ROLLBACK_NETPLAY;
   if (context == RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_INSTANCE)
      return SS_AHEAD;
   if (context == RETRO_SAVESTATE_CONTEXT_SAME_INSTANCE_MANAGED)
      return SS_AHEAD;
   return SS_KEEP;
}

/* (of a game across the link bus every console has a state of its own, and the
 * frontend one of the bus: it loads them all) */
static bool state_can(void)
{
   return !first_boot && !shutdown_core;
}

size_t retro_serialize_size(void)
{
   bool known;
   ss_use_t use = state_use(&known);
   return known ? SS_Size(use) : 0;
}

bool retro_serialize(void *data_, size_t size)
{
   bool known;
   ss_use_t use = state_use(&known);
   return data_ && known && state_can() && SS_Save(data_, size, use);
}

bool retro_unserialize(const void *data_, size_t size)
{
   struct retro_throttle_state throttle;
   bool rewinding, known;
   ss_use_t use = state_use(&known);

   if (!data_ || !known || !state_can())
      return false;
   memset(&throttle, 0, sizeof(throttle));
   rewinding = environ_cb(RETRO_ENVIRONMENT_GET_THROTTLE_STATE, &throttle)
      && throttle.mode == RETRO_THROTTLE_REWINDING;
   if (SS_Load(data_, size, use, rewinding) == SS_REFUSED)
      return false;
   if (use != SS_AHEAD)
   {
      if (rumble_tick)
         IN_StopRumble();
      /* (the options are as they are now, not as they were) */
      options_again = true;
#ifdef HAVE_RHI
      rhi_view_jumps();
#endif
   }
   Com_SetAhead(0);
   return true;
}

int Sys_LinkSave (unsigned char *data, int room)
{
   return Link_StateSave(data, room);
}

int Sys_LinkLoad (const unsigned char *data, int len, int put)
{
   return Link_StateLoad(data, len, put);
}

/* (Capture the Flag's module writes no savegame) */
int Sys_GameHasSaves (void)
{
   return boot_game_module != GAME_MODULE_CTF;
}

const struct retro_vfs_interface_info *Sys_FileInterface (void)
{
   return Disc_Interface() ? Disc_Interface() : &vfs_iface_info;
}

/* The clock, what frames leave over to the next, what the client and the
 * server have for each other, and which keys are down */
void Sys_VisitState (ss_visit_t visit, void *ctx)
{
   SS_VAR(curtime);
   SS_VAR(sys_frame_time);
   SS_VAR(frame_ms_carry);
   SS_VAR(audio_frames_carry);
   SS_VAR(link_given);
   SS_VAR(loopbacks);
   SS_VAR(net_loop_sent);
   SS_VAR(kb_sent);
   SS_VAR(kb_again);
   SS_VAR(kb_buttons);
   SS_VAR(mx_prev);
   SS_VAR(my_prev);
}

void *retro_get_memory_data(unsigned id)
{
   (void)id;
   return NULL;
}

size_t retro_get_memory_size(unsigned id)
{
   (void)id;
   return 0;
}

void retro_cheat_reset(void)
{}

void retro_cheat_set(unsigned index, bool enabled, const char *code)
{
   (void)index;
   (void)enabled;
   (void)code;
}


/* Sound out. The mixer (client/snd_mix.c) writes a frame of it straight
 * into this, as 16-bit or as float pairs, whichever the frontend takes,
 * and it goes to the frontend as it is. */

static union
{
   int16_t s16[AUDIO_BUFFER_SIZE];
   float   f32[AUDIO_BUFFER_SIZE];
} audio_out;

/* What the frontend did not take of a frame's sound waits here and is
 * offered first the next frame: it may take less than it is offered, or
 * nothing for a frame or two while its buffer is full, and nothing of
 * the sound is given up for that unless more than this is waiting. */
static union
{
   int16_t s16[AUDIO_BUFFER_SIZE];
   float   f32[AUDIO_BUFFER_SIZE];
} audio_kept;
static unsigned audio_kept_frames;
static int      audio_kept_float;

/* Offers @frames until all are taken or the frontend takes none; returns
 * how many it took. */
static unsigned audio_offer(const void *data, unsigned frames)
{
   unsigned done = 0;
   while (done < frames)
   {
      unsigned took = use_float_output
           ? (unsigned)audio_batch_cb_float((const float *)data + done * 2, frames - done)
           : (unsigned)audio_batch_cb((const int16_t *)data + done * 2, frames - done);
      if (!took)
         break;
      if (took > frames - done)
         took = frames - done;
      done += took;
   }
   return done;
}

/* The oldest @n frames that wait are gone: taken, or given up */
static void audio_kept_drop(unsigned n)
{
   if (n >= audio_kept_frames)
   {
      audio_kept_frames = 0;
      return;
   }
   audio_kept_frames -= n;
   if (audio_kept_float)
      memmove(audio_kept.f32, audio_kept.f32 + n * 2, (size_t)audio_kept_frames * 2 * sizeof(float));
   else
      memmove(audio_kept.s16, audio_kept.s16 + n * 2, (size_t)audio_kept_frames * 2 * sizeof(int16_t));
}

/* What audio_sample_rate / framerate leaves over, carried to the next
 * frame: the frames handed over come to the rate exactly, whatever the
 * two are. (Dropped, a 44.1 kHz core at 240 fps ran 0.4% short of what it
 * told the frontend, which makes up for it by stretching, or cannot.) */
static void audio_callback(void)
{
   const unsigned room = AUDIO_BUFFER_SIZE >> 1;
   unsigned total  = (unsigned)audio_sample_rate + audio_frames_carry;
   unsigned frames = total / (unsigned)framerate;
   unsigned done   = 0;

   audio_frames_carry = total % (unsigned)framerate;
   if (frames > room)
      frames = room;

   S_Render(&audio_out, (int)frames, use_float_output != 0);

   if (audio_kept_float != (use_float_output != 0))
   {
      audio_kept_float  = use_float_output != 0;
      audio_kept_frames = 0;
   }
   if (audio_kept_frames)
      audio_kept_drop(audio_offer(&audio_kept, audio_kept_frames));
   if (!audio_kept_frames)
      done = audio_offer(&audio_out, frames);
   if (done < frames)
   {
      unsigned rest = frames - done;
      if (audio_kept_frames + rest > room)
         audio_kept_drop(audio_kept_frames + rest - room);
      if (use_float_output)
         memcpy(audio_kept.f32 + audio_kept_frames * 2, audio_out.f32 + done * 2,
               (size_t)rest * 2 * sizeof(float));
      else
         memcpy(audio_kept.s16 + audio_kept_frames * 2, audio_out.s16 + done * 2,
               (size_t)rest * 2 * sizeof(int16_t));
      audio_kept_frames += rest;
   }
}


/* vid.c */

#define REF_SOFTWARE 0

/* The vitaquakeii_renderer option's values this build has, in the order
 * the video menu's driver list shows them */
static const char *renderer_values[] =
{
   "software",
#ifdef HAVE_REF_GL
   "auto",
#endif
#ifdef HAVE_OPENGL
   "opengl",
#endif
#ifdef HAVE_VULKAN
   "vulkan",
#endif
#ifdef HAVE_D3D11
   "d3d11",
#endif
#ifdef HAVE_D3D12
   "d3d12",
#endif
#ifdef HAVE_D3D9
   "d3d9",
#endif
#ifdef HAVE_DEKO3D
   "deko3d",
#endif
#ifdef HAVE_METAL
   "metal",
#endif
   0
};

#ifdef HAVE_REF_GL
static int renderer_value_index(const char *value)
{
   int i;
   for (i = 0; renderer_values[i]; i++)
      if (!strcmp(renderer_values[i], value))
         return i;
   return -1;
}
#endif

cvar_t *vid_ref;

extern cvar_t *gl_picmip;
cvar_t *gl_mode;
#ifdef HAVE_REF_GL
extern cvar_t *gl_driver;
#endif

static menuframework_s  s_opengl_menu;
static menuframework_s *s_current_menu;

static menulist_s       s_mode_list;
static menulist_s       s_ref_list;
static menuslider_s     s_screensize_slider;
static menuslider_s     s_gamma_slider;
static menuslider_s     s_brightness_slider;
static menuslider_s     s_contrast_slider;
static menuaction_s     s_cancel_action;

viddef_t    viddef;             /* global video state */

refexport_t re;

refexport_t GetRefAPI (refimport_t rimp);
refexport_t SWR_GetRefAPI (refimport_t rimp);


/*
   ==========================================================================

   DIRECT LINK GLUE

   ==========================================================================
 */

#define MAXPRINTMSG 4096
void VID_Printf (int print_level, char *fmt, ...)
{
   va_list     argptr;
   char        msg[MAXPRINTMSG];

   va_start(argptr,fmt);
   vsnprintf (msg, sizeof(msg),fmt,argptr);
   va_end(argptr);
   if (print_level == PRINT_ALL)
      Com_Printf("%s", msg);
   else
      Com_DPrintf("%s", msg);
}

void VID_Error (int err_level, char *fmt, ...)
{
   va_list     argptr;
   char        msg[MAXPRINTMSG];

   va_start (argptr,fmt);
   vsnprintf (msg, sizeof(msg),fmt,argptr);
   va_end (argptr);
   Com_Error (err_level, "%s", msg);
}

void VID_NewWindow (int width, int height)
{
   viddef.width = width;
   viddef.height = height;
}

/*
 ** VID_GetModeInfo
 */
typedef struct vidmode_s
{
   const char *description;
   int         width;
   int         height;
} vidmode_t;

vidmode_t vid_modes[] =
{
   { "Mode 0: 320x240",       320,  240 },
   { "Mode 1: 400x240",       400,  240 },
   { "Mode 2: 480x272",       480,  272 },
   { "Mode 3: 512x384",       512,  384 },
   { "Mode 4: 640x368",       640,  368 },
   { "Mode 5: 640x480",       640,  480 },
   { "Mode 6: 720x408",       720,  408 },
   { "Mode 7: 800x600",       800,  600 },
   { "Mode 8: 960x544",       960,  544 },
   { "Mode 9: 1024x768",     1024,  768 },
   { "Mode 10: 1280x720",    1280,  720 },
   { "Mode 11: 1280x800",    1280,  800 },
   { "Mode 12: 1280x1024",   1280, 1024 },
   { "Mode 13: 1360x768",    1360,  768 },
   { "Mode 14: 1366x768",    1366,  768 },
   { "Mode 15: 1440x900",    1440,  900 },
   { "Mode 16: 1600x900",    1600,  900 },
   { "Mode 17: 1680x1050",   1680, 1050 },
   { "Mode 18: 1920x1080",   1920, 1080 },
   { "Mode 19: 1920x1200",   1920, 1200 },
   { "Mode 20: 2560x1080",   2560, 1080 },
   { "Mode 21: 2560x1440",   2560, 1440 },
   { "Mode 22: 2560x1600",   2560, 1600 },
   { "Mode 23: 3440x1440",   3440, 1440 },
   { "Mode 24: 3840x2160",   3840, 2160 },
   { "Mode 25: 5120x2880",   5120, 2880 },
   { "Mode 26: 7680x4320",   7680, 4320 },
   { "Mode 27: 15360x8640", 15360, 8640 },
};

#define VID_NUM_MODES ( sizeof( vid_modes ) / sizeof( vid_modes[0] ) )

int VID_GetMode ( int width, int height )
{
   int i;

   for (i = 0; i < VID_NUM_MODES; i++)
      if ((vid_modes[i].width == width) &&
            (vid_modes[i].height == height))
         return i;

   return -1;
}

qboolean VID_GetModeInfo( int *width, int *height, int mode )
{
   if ( mode < 0 || mode >= VID_NUM_MODES )
      return false;

   *width  = vid_modes[mode].width;
   *height = vid_modes[mode].height;

   return true;
}

/* The video menu's "driver" spinner mirrors the vitaquakeii_renderer core
 * option. Changing it here writes the option value straight back to the
 * frontend so the two always agree; the frontend reflects the new value
 * immediately (and the actual software/OpenGL switch takes effect on the
 * next core load, as it does when the option is changed directly). */
static void DriverCallback( void *unused )
{
#ifdef HAVE_REF_GL
   struct retro_variable var;

   var.key   = "vitaquakeii_renderer";
   var.value = renderer_values[s_ref_list.curvalue];

   environ_cb(RETRO_ENVIRONMENT_SET_VARIABLE, &var);
#endif
}

/* Gamma, brightness and contrast are all CVAR_ARCHIVE (so they persist), and
 * Cvar_SetValue marks them modified, which makes the active renderer rebuild
 * its gamma table on the next frame - the software renderer rebuilds its
 * palette and the GL renderer re-applies the table to its textures - so the
 * change takes effect without a restart. */
static void GammaCallback( void *s )
{
   menuslider_s *slider = ( menuslider_s * ) s;
   float gamma = ( 0.8f - ( slider->curvalue / 10.0f - 0.5f ) ) + 0.5f;

   Cvar_SetValue( "vid_gamma", gamma );
}

static void BrightnessCallback( void *s )
{
   menuslider_s *slider = ( menuslider_s * ) s;

   Cvar_SetValue( "brightness", slider->curvalue * 0.05f - 0.5f );
}

static void ContrastCallback( void *s )
{
   menuslider_s *slider = ( menuslider_s * ) s;

   Cvar_SetValue( "contrast", 0.5f + slider->curvalue * 0.05f );
}

static void ApplyChanges( void *unused )
{
#ifdef HAVE_REF_GL
   if (enable_opengl)
   {
      Cvar_Set( "vid_ref", "gl" );
      Cvar_Set( "gl_driver", "opengl32" );
   }
#endif
   M_ForceMenuOff();
}

static void CancelChanges( void *unused )
{
   M_PopMenu();
}

void    VID_Init (void)
{
   refimport_t _ri;

   viddef.width = scr_width;
   viddef.height = scr_height;

   _ri.Cmd_AddCommand = Cmd_AddCommand;
   _ri.Cmd_RemoveCommand = Cmd_RemoveCommand;
   _ri.Cmd_Argc = Cmd_Argc;
   _ri.Cmd_Argv = Cmd_Argv;
   _ri.Cmd_ExecuteText = Cbuf_ExecuteText;
   _ri.Con_Printf = VID_Printf;
   _ri.Sys_Error = VID_Error;
   _ri.FS_LoadFile = FS_LoadFile;
   _ri.FS_FreeFile = FS_FreeFile;
   _ri.FS_Gamedir = FS_Gamedir;
   _ri.Vid_NewWindow = VID_NewWindow;
   _ri.Cvar_Get = Cvar_Get;
   _ri.Cvar_Set = Cvar_Set;
   _ri.Cvar_SetValue = Cvar_SetValue;
   _ri.Vid_GetModeInfo = VID_GetModeInfo;
   _ri.Vid_MenuInit = VID_MenuInit;

   if (is_soft_render) re = SWR_GetRefAPI(_ri);
#ifdef HAVE_REF_GL
   else re = GetRefAPI(_ri);
#endif
   if (re.api_version != API_VERSION)
      Com_Error (ERR_FATAL, "Re has incompatible api_version");

   /* call the init function */
   if (!re.Init (NULL, NULL))
      Com_Error (ERR_FATAL, "Couldn't start refresh");

   vid_ref = Cvar_Get ("vid_ref", "soft", CVAR_ARCHIVE);
}

void    VID_Shutdown (void)
{
   if (re.Shutdown)
      re.Shutdown ();
}

void    VID_CheckChanges (void)
{
}

void    VID_MenuInit (void)
{
#ifdef HAVE_REF_GL
   if ( !gl_driver )
      gl_driver = Cvar_Get( "gl_driver", "opengl32", 0 );
#endif
   if ( !scr_viewsize )
      scr_viewsize = Cvar_Get ("viewsize", "100", CVAR_ARCHIVE);

   s_screensize_slider.curvalue = scr_viewsize->value/10;

   s_mode_list.curvalue = VID_GetMode ( viddef.width, viddef.height );
   s_mode_list.curvalue = (s_mode_list.curvalue < 0) ? 8 : s_mode_list.curvalue;
   Cvar_SetValue( "gl_mode", s_mode_list.curvalue );

   /* Reflect whatever vitaquakeii_renderer is currently set to in the
    * frontend, so the menu and the core option always agree (rather than
    * always showing OpenGL). Fall back to the live renderer state if the
    * option can't be read. */
#ifdef HAVE_REF_GL
   {
      struct retro_variable var;

      var.key   = "vitaquakeii_renderer";
      var.value = NULL;

      int index = -1;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
         index = renderer_value_index(var.value);
      if (index < 0)
         index = enable_opengl ? renderer_value_index(renderer_option) : REF_SOFTWARE;
      s_ref_list.curvalue = index < 0 ? REF_SOFTWARE : index;
   }
#else
   s_ref_list.curvalue = REF_SOFTWARE;
#endif
   s_opengl_menu.x = viddef.width * 0.50;
   s_opengl_menu.nitems = 0;

   s_ref_list.generic.type = MTYPE_SPINCONTROL;
   s_ref_list.generic.name = "driver";
   s_ref_list.generic.x = 0;
   s_ref_list.generic.y = 0;
   s_ref_list.generic.callback = DriverCallback;
   s_ref_list.itemnames = renderer_values;

   /* gamma, applied live (see GammaCallback). 5..13 maps to vid_gamma
    * 1.3 (darkest) .. 0.5 (brightest), the same sense as stock Quake II. */
   s_gamma_slider.generic.type     = MTYPE_SLIDER;
   s_gamma_slider.generic.name     = "gamma";
   s_gamma_slider.generic.x        = 0;
   s_gamma_slider.generic.y        = 10;
   s_gamma_slider.generic.callback = GammaCallback;
   s_gamma_slider.minvalue         = 5;
   s_gamma_slider.maxvalue         = 13;
   {
      cvar_t *g = Cvar_Get( "vid_gamma", "1.0", CVAR_ARCHIVE );
      s_gamma_slider.curvalue = ( 1.3f - ( g ? g->value : 1.0f ) + 0.5f ) * 10.0f;
   }

   /* brightness (additive) and contrast (scaled about mid-gray), backported
    * from tyrquake and folded into the same gamma table. Both run 0..20 in
    * 0.05 steps: brightness -0.5..0.5 (default 0), contrast 0.5..1.5 (def 1). */
   s_brightness_slider.generic.type     = MTYPE_SLIDER;
   s_brightness_slider.generic.name     = "brightness";
   s_brightness_slider.generic.x        = 0;
   s_brightness_slider.generic.y        = 20;
   s_brightness_slider.generic.callback = BrightnessCallback;
   s_brightness_slider.minvalue         = 0;
   s_brightness_slider.maxvalue         = 20;
   {
      cvar_t *b = Cvar_Get( "brightness", "0.0", CVAR_ARCHIVE );
      s_brightness_slider.curvalue = ( ( b ? b->value : 0.0f ) + 0.5f ) * 20.0f;
   }

   s_contrast_slider.generic.type     = MTYPE_SLIDER;
   s_contrast_slider.generic.name     = "contrast";
   s_contrast_slider.generic.x        = 0;
   s_contrast_slider.generic.y        = 30;
   s_contrast_slider.generic.callback = ContrastCallback;
   s_contrast_slider.minvalue         = 0;
   s_contrast_slider.maxvalue         = 20;
   {
      cvar_t *c = Cvar_Get( "contrast", "1.0", CVAR_ARCHIVE );
      s_contrast_slider.curvalue = ( ( c ? c->value : 1.0f ) - 0.5f ) * 20.0f;
   }

   s_cancel_action.generic.type = MTYPE_ACTION;
   s_cancel_action.generic.name = "cancel";
   s_cancel_action.generic.x    = 0;
   s_cancel_action.generic.y    = 100;
   s_cancel_action.generic.callback = CancelChanges;

   Menu_AddItem( &s_opengl_menu, ( void * ) &s_ref_list );
   Menu_AddItem( &s_opengl_menu, ( void * ) &s_gamma_slider );
   Menu_AddItem( &s_opengl_menu, ( void * ) &s_brightness_slider );
   Menu_AddItem( &s_opengl_menu, ( void * ) &s_contrast_slider );
   Menu_AddItem( &s_opengl_menu, ( void * ) &s_cancel_action );
   Menu_Center( &s_opengl_menu );

   s_opengl_menu.x -= 8;
}

void    VID_MenuDraw (void)
{
   int w, h;
   float scale = SCR_GetMenuScale();

   s_current_menu = &s_opengl_menu;

   /*
    ** draw the banner
    */
   re.DrawGetPicSize( &w, &h, "m_banner_video" );
   re.DrawPic( viddef.width / 2 - (w * scale) / 2, viddef.height /2 - 110 * scale, "m_banner_video", scale );

   /*
    ** move cursor to a reasonable starting position
    */
   Menu_AdjustCursor( s_current_menu, 1 );

   /*
    ** draw the menu
    */
   Menu_Draw( s_current_menu );
}

const char *VID_MenuKey( int k)
{
   menuframework_s *m = s_current_menu;
   static const char *sound = "misc/menu1.wav";

   switch ( k )
   {
      case K_AUX4:
         ApplyChanges( NULL );
         return NULL;
      case K_KP_UPARROW:
      case K_UPARROW:
         m->cursor--;
         Menu_AdjustCursor( m, -1 );
         break;
      case K_KP_DOWNARROW:
      case K_DOWNARROW:
         m->cursor++;
         Menu_AdjustCursor( m, 1 );
         break;
      case K_KP_LEFTARROW:
      case K_LEFTARROW:
         Menu_SlideItem( m, -1 );
         break;
      case K_KP_RIGHTARROW:
      case K_RIGHTARROW:
         Menu_SlideItem( m, 1 );
         break;
      case K_KP_ENTER:
      case K_AUX1:
         if ( !Menu_SelectItem( m ) )
            ApplyChanges( NULL );
         break;
   }

   return sound;
}

#ifdef HAVE_REF_GL
int GLimp_SetMode( int *pwidth, int *pheight, int mode )
{
   /* Resolution (scr_width, scr_height) is set directly
    * by the libretro frontend, so checking the validity
    * of the 'mode' argument here is irrelevant */
#if 0
   int width, height;

   ri.Con_Printf ( PRINT_ALL, " %d %d\n", scr_width, scr_height );
   ri.Con_Printf ( PRINT_ALL, "Initializing OpenGL display\n");
   ri.Con_Printf ( PRINT_ALL, "...setting mode %d:", mode );

   if ( !ri.Vid_GetModeInfo( &width, &height, mode ) )
   {
      ri.Con_Printf( PRINT_ALL, " invalid mode\n" );
      return rserr_invalid_mode;
   }
#endif

   /* destroy the existing window */
   GLimp_Shutdown ();

   *pwidth  = scr_width;
   *pheight = scr_height;
   ri.Vid_NewWindow (scr_width, scr_height);

   if (!gl_set) GLimp_InitGL();

   return rserr_ok;
}
#endif

/* input.c */

cvar_t *in_joystick;
cvar_t *leftanalog_sensitivity;
cvar_t *rightanalog_sensitivity;
cvar_t *vert_motioncam_sensitivity;
cvar_t *hor_motioncam_sensitivity;
extern cvar_t *use_gyro;
extern cvar_t *pstv_rumble;
extern cvar_t *gl_xflip;

void IN_Init (void)
{
   in_joystick	= Cvar_Get ("in_joystick", "1",	CVAR_ARCHIVE);
   leftanalog_sensitivity = Cvar_Get ("leftanalog_sensitivity", "2.0", CVAR_ARCHIVE);
   rightanalog_sensitivity = Cvar_Get ("rightanalog_sensitivity", "2.0", CVAR_ARCHIVE);
   vert_motioncam_sensitivity = Cvar_Get ("vert_motioncam_sensitivity", "2.0", CVAR_ARCHIVE);
   hor_motioncam_sensitivity = Cvar_Get ("hor_motioncam_sensitivity", "2.0", CVAR_ARCHIVE);
   use_gyro = Cvar_Get ("use_gyro", "0", CVAR_ARCHIVE);
   pstv_rumble	= Cvar_Get ("pstv_rumble", "1",	CVAR_ARCHIVE);

   rumble_tick = curtime;
}

void IN_Shutdown (void)
{
}

void IN_Commands (void)
{
}

void IN_Frame (void)
{
}

void IN_StartRumble (void)
{
   if (!pstv_rumble->value) return;

   uint16_t strength_strong = 0xffff;
   if (!rumble.set_rumble_state)
      return;

   rumble.set_rumble_state(0, RETRO_RUMBLE_STRONG, strength_strong);
   rumble_tick = curtime;
}

void IN_StopRumble (void)
{
   if (!rumble.set_rumble_state)
      return;

   rumble.set_rumble_state(0, RETRO_RUMBLE_STRONG, 0);
   rumble_tick = 0;
}

void IN_Move (usercmd_t *cmd)
{
   /* (through a scope one turns as much slower as things are nearer) */
   float aim = CL_AimScale () * sensitivity->value;

   if (quake_input_device == RETRO_DEVICE_KEYBOARD)
   {
      int mx, my;
      float mx_delta;
      float my_delta;

      /* Mouse look */
      mx = input_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_X);
      my = input_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_Y);

      /* (what the mouse moved in this frame is that much of a turn at
       * any frame rate: a frame half as long holds half the movement
       * already) */
      mx_delta = 0.03f * (aim *
            ((float)mx + (float)mx_prev) * 0.5f);
      my_delta = 0.03f * (aim *
            ((float)my + (float)my_prev) * 0.5f);

      /* (...and turns the view in the game, not behind a menu or the
       * console) */
      if (cls.key_dest == key_game)
      {
         if (enable_opengl && gl_xflip->value)
            cl.viewangles[YAW] += mx_delta;
         else
            cl.viewangles[YAW] -= mx_delta;

         /* (up and down the way the "invert Y" option has the stick) */
         cl.viewangles[PITCH] += my_delta * (float)invert_y_axis;
      }

      mx_prev = mx;
      my_prev = my;
   }
   else
   {
      float speed;
      int lsx, lsy, rsx, rsy;

      if ((in_speed.state & 1) ^ (int)cl_run->value)
         speed = 2.0f;
      else
         speed = 1.0f;

      /* Left stick move */
      lsx = input_cb(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT,
            RETRO_DEVICE_ID_ANALOG_X);
      lsy = input_cb(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT,
            RETRO_DEVICE_ID_ANALOG_Y);

      if (lsx > analog_deadzone || lsx < -analog_deadzone)
      {
         float lx_delta;

         if (lsx > analog_deadzone)
            lsx = lsx - analog_deadzone;
         if (lsx < -analog_deadzone)
            lsx = lsx + analog_deadzone;

         lx_delta = (speed * (float)cl_sidespeed->value * (float)lsx) /
            (float)(ANALOG_RANGE - analog_deadzone);

         if (enable_opengl && gl_xflip->value)
            cmd->sidemove -= lx_delta;
         else
            cmd->sidemove += lx_delta;
      }

      if (lsy > analog_deadzone || lsy < -analog_deadzone)
      {
         if (lsy > analog_deadzone)
            lsy = lsy - analog_deadzone;
         if (lsy < -analog_deadzone)
            lsy = lsy + analog_deadzone;

         cmd->forwardmove -= (speed * (float)cl_forwardspeed->value * (float)lsy) /
            (float)(ANALOG_RANGE - analog_deadzone);
      }

      /* Right stick Look */
      rsx = input_cb(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT,
            RETRO_DEVICE_ID_ANALOG_X);
      rsy = invert_y_axis * input_cb(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT,
            RETRO_DEVICE_ID_ANALOG_Y);

      if (rsx > analog_deadzone || rsx < -analog_deadzone)
      {
         float rx_delta;

         if (rsx > analog_deadzone)
            rsx = rsx - analog_deadzone;
         if (rsx < -analog_deadzone)
            rsx = rsx + analog_deadzone;

         /* For now we are sharing the sensitivity with the mouse setting */
         rx_delta = (aim * (float)rsx /
               (float)(ANALOG_RANGE - analog_deadzone)) /
            ((float)framerate / 60.0f);

         if (enable_opengl && gl_xflip->value)
            cl.viewangles[YAW] += rx_delta;
         else
            cl.viewangles[YAW] -= rx_delta;
      }

      if (rsy > analog_deadzone || rsy < -analog_deadzone)
      {
         /* Have to correct for widescreen aspect ratios,
          * otherwise vertical motion is too fast */
         float aspect_correction = (float)(4 * viddef.height) /
            (float)(3 * viddef.width);

         if (rsy > analog_deadzone)
            rsy = rsy - analog_deadzone;
         if (rsy < -analog_deadzone)
            rsy = rsy + analog_deadzone;

         cl.viewangles[PITCH] -= (aspect_correction * aim * (float)rsy /
               (float)(ANALOG_RANGE - analog_deadzone)) /
            ((float)framerate / 60.0f);
      }
   }

   if (cl.viewangles[PITCH] > 80)
      cl.viewangles[PITCH] = 80;
   if (cl.viewangles[PITCH] < -70)
      cl.viewangles[PITCH] = -70;
}

void IN_Activate (qboolean active)
{
}

void IN_ActivateMouse (void)
{
}

void IN_DeactivateMouse (void)
{
}

void IN_MouseEvent (int mstate)
{
}
