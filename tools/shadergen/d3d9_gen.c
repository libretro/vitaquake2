/* The Direct3D 9 renderer's vertex shaders as its bytecode: shader model
 * 2.0 beside the fixed-function pixel stages, and for the particles, which
 * are instances, 3.0 with the pixel shader that has to go with it. See
 * shadergen.c for what they compute: the rows of constants are the
 * registers of the same number, the motion vectors' left out. */
#include "shadergen.h"
#include "vertex_ir.h"

enum
{
   OP_MOV = 1, OP_ADD = 2, OP_MAD = 4, OP_MUL = 5, OP_DP3 = 8, OP_DP4 = 9, OP_MIN = 10, OP_MAX = 11, OP_SLT = 12,
   OP_FRC = 19, OP_DCL = 31, OP_ABS = 35, OP_MOVA = 46, OP_TEXLD = 66, OP_DEF = 81
};
enum { R_TEMP = 0, R_INPUT = 1, R_CONST = 2, R_ADDRESS = 3, R_RASTER = 4, R_COLOUR = 5, R_COORD = 6, R_TARGET = 8, R_SAMPLER = 10 };
enum { USE_POSITION = 0, USE_TEXCOORD = 5, USE_COLOR = 10 };
#define SW(a, b, c, d) ((a) | ((b) << 2) | ((c) << 4) | ((d) << 6))
#define XYZW SW(0, 1, 2, 3)
#define ALL(c) SW(c, c, c, c)
#define NEG 0x100
#define RELATIVE 0x200 /* the register the address register is added to */

/* the shaders' own numbers, clear of the table */
#define C_255  80 /* 255, 0.5, 0.25, 4 */
#define C_STEP 81 /* 0, 1, 2, 3 */
#define C_WARP 82 /* 1 / 255, 0.125 * 256 / (2 pi), 1 / 256, 256 */
#define C_SIZE 83 /* 20, 0.004, 1, 0.0625 */

static uint32_t *w;
static unsigned n, at;

static uint32_t reg(unsigned type, unsigned number)
{
   return 0x80000000u | ((type & 7) << 28) | ((type & 0x18) << 8) | number;
}

static void op(unsigned code)
{
   at = n;
   w[n++] = code;
}

static void done(void)
{
   w[at] |= (uint32_t)(n - at - 1) << 24;
}

static void dst(unsigned type, unsigned number, unsigned mask)
{
   w[n++] = reg(type, number) | (mask << 16);
}

static void src(unsigned type, unsigned number, unsigned swizzle)
{
   w[n++] = reg(type, number) | ((swizzle & 0xff) << 16) | ((swizzle & NEG) ? 1u << 24 : 0)
      | ((swizzle & RELATIVE) ? 1u << 13 : 0);
   if (swizzle & RELATIVE)
      w[n++] = reg(R_ADDRESS, 0) | (ALL(0) << 16);
}

static void op1(unsigned code, unsigned dt, unsigned d, unsigned mask, unsigned at_, unsigned a, unsigned as)
{
   op(code); dst(dt, d, mask); src(at_, a, as); done();
}

static void op2(unsigned code, unsigned dt, unsigned d, unsigned mask, unsigned at_, unsigned a, unsigned as,
      unsigned bt, unsigned b, unsigned bs)
{
   op(code); dst(dt, d, mask); src(at_, a, as); src(bt, b, bs); done();
}

static void mad(unsigned dt, unsigned d, unsigned mask, unsigned at_, unsigned a, unsigned as,
      unsigned bt, unsigned b, unsigned bs, unsigned ct, unsigned c, unsigned cs)
{
   op(OP_MAD); dst(dt, d, mask); src(at_, a, as); src(bt, b, bs); src(ct, c, cs); done();
}

static void dcl(unsigned usage, unsigned index, unsigned type, unsigned number, unsigned mask)
{
   op(OP_DCL);
   w[n++] = 0x80000000u | usage | (index << 16);
   dst(type, number, mask);
   done();
}

static void def(unsigned number, float x, float y, float z, float u)
{
   float v[4];
   v[0] = x; v[1] = y; v[2] = z; v[3] = u;
   op(OP_DEF);
   dst(R_CONST, number, 0xf);
   memcpy(&w[n], v, sizeof(v));
   n += 4;
   done();
}

/* clip = rows . r0 */
static void clip(unsigned type)
{
   unsigned i;
   for (i = 0; i < 4; i++)
      op2(OP_DP4, type, 0, 1u << i, R_TEMP, 0, XYZW, R_CONST, i, XYZW);
}

/* r1.@out = number r1.x of the table, whole; r2 and the rest of r1 go */
static void table(unsigned out)
{
   op2(OP_MUL, R_TEMP, 1, 2, R_TEMP, 1, ALL(0), R_CONST, C_255, ALL(2));
   op1(OP_FRC, R_TEMP, 1, 4, R_TEMP, 1, ALL(1));
   op2(OP_ADD, R_TEMP, 1, 2, R_TEMP, 1, ALL(1), R_TEMP, 1, ALL(2) | NEG);
   op2(OP_MUL, R_TEMP, 1, 4, R_TEMP, 1, ALL(2), R_CONST, C_255, ALL(3));
   op1(OP_MOVA, R_ADDRESS, 0, 1, R_TEMP, 1, ALL(1));
   op2(OP_ADD, R_TEMP, 2, 0xf, R_TEMP, 1, ALL(2), R_CONST, C_STEP, XYZW | NEG);
   op1(OP_ABS, R_TEMP, 2, 0xf, R_TEMP, 2, XYZW);
   op2(OP_ADD, R_TEMP, 2, 0xf, R_CONST, C_STEP, ALL(1), R_TEMP, 2, XYZW | NEG);
   op2(OP_MAX, R_TEMP, 2, 0xf, R_TEMP, 2, XYZW, R_CONST, C_STEP, ALL(0));
   op2(OP_DP4, R_TEMP, 1, out, R_TEMP, 2, XYZW, R_CONST, TABLE_ROW, XYZW | RELATIVE);
}

static unsigned model(void)
{
   def(C_255, 255.0f, 0.5f, 0.25f, 4.0f);
   def(C_STEP, 0.0f, 1.0f, 2.0f, 3.0f);
   def(C_WARP, 1.0f / 255.0f, 0.0f, 0.0f, 0.0f);
   /* (shader model 2 has an input declared whole: Windows makes no shader
    * of one that is not, and the frame was drawn by the fixed function) */
   dcl(USE_TEXCOORD, 0, R_INPUT, 0, 0xf);
   /* (the poses' bytes are read as a colour's, which every device can: the
    * first is blue) */
   dcl(USE_POSITION, 0, R_INPUT, 1, 0xf);
   dcl(USE_POSITION, 1, R_INPUT, 2, 0xf);
   op1(OP_MOV, R_TEMP, 0, 0x7, R_CONST, 10, XYZW);
   mad(R_TEMP, 0, 0x7, R_INPUT, 2, SW(2, 1, 0, 3), R_CONST, 12, XYZW, R_TEMP, 0, XYZW);
   mad(R_TEMP, 0, 0x7, R_INPUT, 1, SW(2, 1, 0, 3), R_CONST, 11, XYZW, R_TEMP, 0, XYZW);
   op1(OP_MOV, R_TEMP, 0, 0x8, R_CONST, C_STEP, ALL(1));
   clip(R_RASTER);
   mad(R_TEMP, 1, 1, R_INPUT, 1, ALL(3), R_CONST, C_255, ALL(0), R_CONST, C_255, ALL(1));
   op1(OP_FRC, R_TEMP, 1, 2, R_TEMP, 1, ALL(0));
   op2(OP_ADD, R_TEMP, 1, 1, R_TEMP, 1, ALL(0), R_TEMP, 1, ALL(1) | NEG);
   table(1);
   /* the colour as the CPU packs it: held to 0..1, in 255ths */
   op2(OP_MUL, R_TEMP, 3, 0x7, R_TEMP, 1, ALL(0), R_CONST, 13, XYZW);
   op2(OP_MAX, R_TEMP, 3, 0x7, R_TEMP, 3, XYZW, R_CONST, C_STEP, ALL(0));
   op2(OP_MIN, R_TEMP, 3, 0x7, R_TEMP, 3, XYZW, R_CONST, C_STEP, ALL(1));
   mad(R_TEMP, 3, 0x7, R_TEMP, 3, XYZW, R_CONST, C_255, ALL(0), R_CONST, C_255, ALL(1));
   op1(OP_FRC, R_TEMP, 4, 0x7, R_TEMP, 3, XYZW);
   op2(OP_ADD, R_TEMP, 3, 0x7, R_TEMP, 3, XYZW, R_TEMP, 4, XYZW | NEG);
   op2(OP_MUL, R_TEMP, 3, 0x7, R_TEMP, 3, XYZW, R_CONST, C_WARP, ALL(0));
   op1(OP_MOV, R_TEMP, 3, 0x8, R_CONST, 10, ALL(3));
   op1(OP_MOV, R_COLOUR, 0, 0xf, R_TEMP, 3, XYZW);
   op1(OP_MOV, R_COORD, 0, 0x3, R_INPUT, 0, XYZW);
   return n;
}

/* r1.w = how far the warp takes a coordinate, by component @c of the other */
static void warp_of(unsigned c)
{
   op2(OP_MUL, R_TEMP, 4, 1, R_INPUT, 1, ALL(c), R_CONST, C_WARP, ALL(1));
   op2(OP_ADD, R_TEMP, 4, 0x6, R_TEMP, 4, ALL(0), R_CONST, 10, SW(0, 1, 2, 2));
   op1(OP_FRC, R_TEMP, 4, 8, R_TEMP, 4, ALL(1));
   op2(OP_ADD, R_TEMP, 1, 1, R_TEMP, 4, ALL(1), R_TEMP, 4, ALL(3) | NEG);
   /* (cut towards nought, as C makes an integer) */
   op2(OP_SLT, R_TEMP, 4, 8, R_CONST, C_STEP, ALL(0), R_TEMP, 4, ALL(3));
   op2(OP_SLT, R_TEMP, 4, 4, R_TEMP, 4, ALL(2), R_CONST, C_STEP, ALL(0));
   mad(R_TEMP, 1, 1, R_TEMP, 4, ALL(3), R_TEMP, 4, ALL(2), R_TEMP, 1, ALL(0));
   op2(OP_MUL, R_TEMP, 1, 1, R_TEMP, 1, ALL(0), R_CONST, C_WARP, ALL(2));
   op1(OP_FRC, R_TEMP, 1, 1, R_TEMP, 1, ALL(0));
   op2(OP_MUL, R_TEMP, 1, 1, R_TEMP, 1, ALL(0), R_CONST, C_WARP, ALL(3));
   table(8);
   op2(OP_MUL, R_TEMP, 1, 8, R_TEMP, 1, ALL(3), R_CONST, 10, ALL(0));
}

static unsigned warp(void)
{
   def(C_255, 255.0f, 0.5f, 0.25f, 4.0f);
   def(C_STEP, 0.0f, 1.0f, 2.0f, 3.0f);
   def(C_WARP, 1.0f / 255.0f, 5.09295818f, 1.0f / 256.0f, 256.0f);
   dcl(USE_POSITION, 0, R_INPUT, 0, 0xf);
   dcl(USE_TEXCOORD, 0, R_INPUT, 1, 0xf);
   op1(OP_MOV, R_TEMP, 0, 0x7, R_INPUT, 0, XYZW);
   op1(OP_MOV, R_TEMP, 0, 0x8, R_CONST, C_STEP, ALL(1));
   clip(R_RASTER);
   warp_of(1);
   op2(OP_ADD, R_TEMP, 3, 1, R_INPUT, 1, ALL(0), R_TEMP, 1, ALL(3));
   op2(OP_ADD, R_TEMP, 3, 1, R_TEMP, 3, ALL(0), R_CONST, 10, ALL(3));
   warp_of(0);
   op2(OP_ADD, R_TEMP, 3, 2, R_INPUT, 1, ALL(1), R_TEMP, 1, ALL(3));
   op2(OP_MUL, R_COORD, 0, 0x3, R_TEMP, 3, XYZW, R_CONST, 12, ALL(0));
   op1(OP_MOV, R_COLOUR, 0, 0xf, R_CONST, 11, XYZW);
   return n;
}

static unsigned particle(void)
{
   def(C_STEP, 0.0f, 1.0f, 2.0f, 3.0f);
   def(C_SIZE, 20.0f, 0.004f, 1.0f, 0.0625f);
   dcl(USE_TEXCOORD, 0, R_INPUT, 0, 0x3);
   dcl(USE_POSITION, 0, R_INPUT, 1, 0x7);
   dcl(USE_COLOR, 0, R_INPUT, 2, 0xf);
   dcl(USE_POSITION, 0, R_COORD, 0, 0xf);
   dcl(USE_TEXCOORD, 0, R_COORD, 1, 0x3);
   dcl(USE_COLOR, 0, R_COORD, 2, 0xf);
   op2(OP_ADD, R_TEMP, 0, 0x7, R_INPUT, 1, XYZW, R_CONST, 13, XYZW | NEG);
   op2(OP_DP3, R_TEMP, 0, 8, R_TEMP, 0, XYZW, R_CONST, 12, XYZW);
   op2(OP_SLT, R_TEMP, 1, 1, R_TEMP, 0, ALL(3), R_CONST, C_SIZE, ALL(0));
   mad(R_TEMP, 1, 2, R_TEMP, 0, ALL(3), R_CONST, C_SIZE, ALL(1), R_CONST, C_SIZE, ALL(2));
   op2(OP_ADD, R_TEMP, 1, 8, R_CONST, C_SIZE, ALL(2), R_TEMP, 1, ALL(1) | NEG);
   mad(R_TEMP, 1, 4, R_TEMP, 1, ALL(0), R_TEMP, 1, ALL(3), R_TEMP, 1, ALL(1));
   op2(OP_MUL, R_TEMP, 2, 0x7, R_INPUT, 0, ALL(0), R_CONST, 10, XYZW);
   mad(R_TEMP, 2, 0x7, R_INPUT, 0, ALL(1), R_CONST, 11, XYZW, R_TEMP, 2, XYZW);
   mad(R_TEMP, 0, 0x7, R_TEMP, 2, XYZW, R_TEMP, 1, ALL(2), R_INPUT, 1, XYZW);
   op1(OP_MOV, R_TEMP, 0, 0x8, R_CONST, C_STEP, ALL(1));
   clip(R_COORD);
   op2(OP_ADD, R_COORD, 1, 0x3, R_INPUT, 0, XYZW, R_CONST, C_SIZE, ALL(3));
   op1(OP_MOV, R_COORD, 2, 0xf, R_INPUT, 2, XYZW);
   return n;
}

unsigned d3d9_vertex_kind(uint32_t *out, int kind)
{
   w = out;
   n = 0;
   w[n++] = kind == VERTEX_PARTICLE ? 0xfffe0300u : 0xfffe0200u;
   if (kind == VERTEX_WARP)
      warp();
   else if (kind == VERTEX_MODEL)
      model();
   else
      particle();
   w[n++] = 0x0000ffffu;
   return n;
}

unsigned d3d9_pixel(uint32_t *out)
{
   w = out;
   n = 0;
   w[n++] = 0xffff0300u;
   dcl(USE_TEXCOORD, 0, R_INPUT, 0, 0x3);
   dcl(USE_COLOR, 0, R_INPUT, 1, 0xf);
   op(OP_DCL); w[n++] = 0x80000000u | (2u << 27); dst(R_SAMPLER, 0, 0xf); done();
   op2(OP_TEXLD, R_TEMP, 0, 0xf, R_INPUT, 0, XYZW, R_SAMPLER, 0, XYZW);
   op2(OP_MUL, R_TARGET, 0, 0xf, R_TEMP, 0, XYZW, R_INPUT, 1, XYZW);
   w[n++] = 0x0000ffffu;
   return n;
}
