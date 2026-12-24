/* The Direct3D 11 renderer's two shaders as DXBC: shader model 4.0
 * instruction tokens with their signatures, in a checksummed container.
 * See shadergen.c for what they compute. */
#include "shadergen.h"
#include "vertex_ir.h"

/* --- the container's checksum: MD5 with Direct3D's padding --- */

static uint32_t rol(uint32_t x, unsigned c) { return (x << c) | (x >> (32 - c)); }

static void md5_block(uint32_t *state, const unsigned char *p)
{
   static const unsigned char shift[64] =
   {
      7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
      5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
      4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
      6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21
   };
   static const uint32_t k[64] =
   {
      0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
      0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
      0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
      0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
      0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
      0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
      0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
      0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391
   };
   uint32_t m[16], a = state[0], b = state[1], c = state[2], d = state[3];
   unsigned i;
   for (i = 0; i < 16; i++)
      m[i] = (uint32_t)p[i * 4] | ((uint32_t)p[i * 4 + 1] << 8) | ((uint32_t)p[i * 4 + 2] << 16) | ((uint32_t)p[i * 4 + 3] << 24);
   for (i = 0; i < 64; i++)
   {
      uint32_t f, t;
      unsigned g;
      if (i < 16)      { f = (b & c) | (~b & d); g = i; }
      else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
      else if (i < 48) { f = b ^ c ^ d;          g = (3 * i + 5) & 15; }
      else             { f = c ^ (b | ~d);       g = (7 * i) & 15; }
      t = d;
      d = c;
      c = b;
      b = b + rol(a + f + k[i] + m[g], shift[i]);
      a = t;
   }
   state[0] += a;
   state[1] += b;
   state[2] += c;
   state[3] += d;
}

static void put32(unsigned char *p, uint32_t v)
{
   p[0] = (unsigned char)v;
   p[1] = (unsigned char)(v >> 8);
   p[2] = (unsigned char)(v >> 16);
   p[3] = (unsigned char)(v >> 24);
}

void dxbc_checksum(const unsigned char *data, unsigned size, unsigned char *digest)
{
   uint32_t state[4];
   unsigned char block[64];
   unsigned full = size / 64, rest = size % 64, i;
   state[0] = 0x67452301;
   state[1] = 0xefcdab89;
   state[2] = 0x98badcfe;
   state[3] = 0x10325476;
   for (i = 0; i < full; i++)
      md5_block(state, data + i * 64);
   data += full * 64;
   if (rest >= 56)
   {
      memset(block, 0, sizeof(block));
      memcpy(block, data, rest);
      block[rest] = 0x80;
      md5_block(state, block);
      memset(block, 0, sizeof(block));
      put32(block, size * 8);
      put32(block + 60, (size * 2) | 1);
      md5_block(state, block);
   }
   else
   {
      memset(block, 0, sizeof(block));
      put32(block, size * 8);
      memcpy(block + 4, data, rest);
      block[4 + rest] = 0x80;
      put32(block + 60, (size * 2) | 1);
      md5_block(state, block);
   }
   for (i = 0; i < 4; i++)
      put32(digest + i * 4, state[i]);
}

/* --- tokens --- */

static uint32_t t[4096];
static unsigned tn;

enum
{
   OP_FTOI = 27, OP_IADD = 30, OP_LT = 49, OP_MAX = 52, OP_MOVC = 55, OP_ROUND_NI = 65,
   OP_ADD = 0, OP_DISCARD = 13, OP_DIV = 14, OP_DP4 = 17, OP_GE = 29, OP_MAD = 50, OP_MOV = 54, OP_MUL = 56,
   OP_RET = 62, OP_SAMPLE_B = 74, OP_DCL_RESOURCE = 88, OP_DCL_CONSTANT_BUFFER = 89, OP_DCL_SAMPLER = 90,
   OP_DCL_INPUT = 95, OP_DCL_INPUT_PS = 98, OP_DCL_INPUT_PS_SIV = 100, OP_DCL_OUTPUT = 101, OP_DCL_OUTPUT_SIV = 103, OP_DCL_TEMPS = 104
};
enum { T_TEMP = 0, T_INPUT = 1, T_OUTPUT = 2, T_IMM = 4, T_SAMPLER = 6, T_RESOURCE = 7, T_CB = 8 };
#define X 0
#define Y 1
#define Z 2
#define W 3
#define SW(a, b, c, d) ((a) | ((b) << 2) | ((c) << 4) | ((d) << 6))
#define XYZW SW(X, Y, Z, W)
#define NEG 0x100 /* on a swizzle: the operand is negated */

static unsigned op_at;

static void begin(unsigned opcode)
{
   op_at = tn;
   t[tn++] = opcode;
}

static void end(void)
{
   t[op_at] |= (tn - op_at) << 24;
}

/* r, v or o register @reg, written under @mask */
static void dst(unsigned type, unsigned reg, unsigned mask)
{
   t[tn++] = 2 | (mask << 4) | (type << 12) | (1 << 20);
   t[tn++] = reg;
}

static void src_token(unsigned type, unsigned swizzle, unsigned dims)
{
   t[tn++] = 2 | (1 << 2) | ((swizzle & 0xff) << 4) | (type << 12) | (dims << 20) | ((swizzle & NEG) ? 0x80000000u : 0);
   if (swizzle & NEG)
      t[tn++] = 0x41; /* extended: operand modifier, negate */
}

static void src(unsigned type, unsigned reg, unsigned swizzle)
{
   src_token(type, swizzle, 1);
   t[tn++] = reg;
}

/* one component of a register */
static void src1(unsigned type, unsigned reg, unsigned comp)
{
   t[tn++] = 2 | (2 << 2) | (comp << 4) | (type << 12) | (1 << 20);
   t[tn++] = reg;
}

static void cb(unsigned rowi, unsigned swizzle)
{
   src_token(T_CB, swizzle, 2);
   t[tn++] = 0;
   t[tn++] = rowi;
}

static void cb1(unsigned rowi, unsigned comp)
{
   t[tn++] = 2 | (2 << 2) | (comp << 4) | (T_CB << 12) | (2 << 20);
   t[tn++] = 0;
   t[tn++] = rowi;
}

static void imm1(float f)
{
   t[tn++] = 1 | (T_IMM << 12);
   memcpy(&t[tn++], &f, 4);
}

static void dcl_cb(void)
{
   begin(OP_DCL_CONSTANT_BUFFER);
   t[tn++] = 2 | (1 << 2) | (XYZW << 4) | (T_CB << 12) | (2 << 20);
   t[tn++] = 0;
   t[tn++] = 10;
   end();
}

static void dcl_reg(unsigned opcode, unsigned type, unsigned reg, unsigned mask)
{
   begin(opcode);
   dst(type, reg, mask);
   end();
}

/* --- the container --- */

typedef struct sig_element
{
   const char *name;
   unsigned index, sysvalue, reg, mask, rw;
} sig_element;

static unsigned char *cp;

static void c32(uint32_t v)
{
   put32(cp, v);
   cp += 4;
}

static unsigned char *chunk_begin(const char *fourcc)
{
   memcpy(cp, fourcc, 4);
   cp += 8;
   return cp;
}

static void chunk_end(unsigned char *start)
{
   while ((cp - start) & 3)
      *cp++ = 0xab;
   put32(start - 4, (uint32_t)(cp - start));
}

static void signature(const char *fourcc, const sig_element *e, unsigned count)
{
   unsigned char *start = chunk_begin(fourcc);
   unsigned i, j, names = 8 + count * 24;
   unsigned offsets[8];
   /* each distinct name once */
   for (i = 0; i < count; i++)
   {
      for (j = 0; j < i; j++)
         if (!strcmp(e[j].name, e[i].name))
            break;
      if (j < i)
         offsets[i] = offsets[j];
      else
      {
         offsets[i] = names;
         names += (unsigned)strlen(e[i].name) + 1;
      }
   }
   c32(count);
   c32(8);
   for (i = 0; i < count; i++)
   {
      c32(offsets[i]);
      c32(e[i].index);
      c32(e[i].sysvalue);
      c32(3); /* float */
      c32(e[i].reg);
      c32(e[i].mask | (e[i].rw << 8));
   }
   for (i = 0; i < count; i++)
   {
      for (j = 0; j < i; j++)
         if (!strcmp(e[j].name, e[i].name))
            break;
      if (j == i)
      {
         strcpy((char *)cp, e[i].name);
         cp += strlen(e[i].name) + 1;
      }
   }
   chunk_end(start);
}

static unsigned container(unsigned char *out, const sig_element *in, unsigned nin, const sig_element *os, unsigned nos, unsigned version)
{
   unsigned char *chunk[3], *start;
   unsigned i;
   cp = out;
   memcpy(cp, "DXBC", 4);
   cp += 4;
   memset(cp, 0, 16);
   cp += 16;
   c32(1);
   c32(0); /* size */
   c32(3);
   cp += 12; /* chunk offsets */
   chunk[0] = cp;
   signature("ISGN", in, nin);
   chunk[1] = cp;
   signature("OSGN", os, nos);
   chunk[2] = cp;
   start = chunk_begin("SHDR");
   c32(version);
   c32(tn + 2);
   for (i = 0; i < tn; i++)
      c32(t[i]);
   chunk_end(start);
   for (i = 0; i < 3; i++)
      put32(out + 32 + i * 4, (uint32_t)(chunk[i] - out));
   put32(out + 24, (uint32_t)(cp - out));
   dxbc_checksum(out + 20, (unsigned)(cp - out) - 20, out + 4);
   return (unsigned)(cp - out);
}

/* what goes from the vertex shader to the pixel shader */
static const sig_element between[5] =
{
   { "SV_Position", 0, 1, 0, 0xf, 0 },
   { "TEXCOORD", 0, 0, 1, 0x3, 0 },
   { "COLOR", 0, 0, 2, 0xf, 0 },
   { "TEXCOORD", 1, 0, 3, 0x7, 0 },
   { "TEXCOORD", 2, 0, 4, 0x7, 0 }
};

unsigned dxbc_vertex(unsigned char *out)
{
   static const sig_element in[3] =
   {
      { "POSITION", 0, 0, 0, 0x7, 0x7 },
      { "COLOR", 0, 0, 1, 0xf, 0xf },
      { "TEXCOORD", 0, 0, 2, 0x3, 0x3 }
   };
   sig_element os[5];
   unsigned i;
   /* an output's second mask is the components never written */
   for (i = 0; i < 5; i++)
   {
      os[i] = between[i];
      os[i].rw = 0xf & ~between[i].mask;
   }
   tn = 0;
   dcl_cb();
   dcl_reg(OP_DCL_INPUT, T_INPUT, 0, 0x7);
   dcl_reg(OP_DCL_INPUT, T_INPUT, 1, 0xf);
   dcl_reg(OP_DCL_INPUT, T_INPUT, 2, 0x3);
   begin(OP_DCL_OUTPUT_SIV); dst(T_OUTPUT, 0, 0xf); t[tn++] = 1; end();
   dcl_reg(OP_DCL_OUTPUT, T_OUTPUT, 1, 0x3);
   dcl_reg(OP_DCL_OUTPUT, T_OUTPUT, 2, 0xf);
   dcl_reg(OP_DCL_OUTPUT, T_OUTPUT, 3, 0x7);
   dcl_reg(OP_DCL_OUTPUT, T_OUTPUT, 4, 0x7);
   begin(OP_DCL_TEMPS); t[tn++] = 2; end();
   /* r0 = (position, 1) */
   begin(OP_MOV); dst(T_TEMP, 0, 0x7); src(T_INPUT, 0, SW(X, Y, Z, X)); end();
   begin(OP_MOV); dst(T_TEMP, 0, 0x8); imm1(1.0f); end();
   /* r1 = clip */
   for (i = 0; i < 4; i++)
   {
      begin(OP_DP4); dst(T_TEMP, 1, 1u << i); cb(i, XYZW); src(T_TEMP, 0, XYZW); end();
   }
   begin(OP_MOV); dst(T_OUTPUT, 0, 0xf); src(T_TEMP, 1, XYZW); end();
   begin(OP_MOV); dst(T_OUTPUT, 1, 0x3); src(T_INPUT, 2, SW(X, Y, X, X)); end();
   begin(OP_MOV); dst(T_OUTPUT, 2, 0xf); src(T_INPUT, 1, XYZW); end();
   /* o3 = (clip.xy - c8.xy * clip.w, clip.w) */
   begin(OP_MAD); dst(T_OUTPUT, 3, 0x3); cb(8, SW(X, Y, X, X) | NEG); src(T_TEMP, 1, SW(W, W, W, W)); src(T_TEMP, 1, SW(X, Y, X, X)); end();
   begin(OP_MOV); dst(T_OUTPUT, 3, 0x4); src1(T_TEMP, 1, W); end();
   /* o4 = where it was */
   begin(OP_DP4); dst(T_OUTPUT, 4, 0x1); cb(4, XYZW); src(T_TEMP, 0, XYZW); end();
   begin(OP_DP4); dst(T_OUTPUT, 4, 0x2); cb(5, XYZW); src(T_TEMP, 0, XYZW); end();
   begin(OP_DP4); dst(T_OUTPUT, 4, 0x4); cb(7, XYZW); src(T_TEMP, 0, XYZW); end();
   begin(OP_RET); end();
   return container(out, in, 3, os, 5, 0x00010040);
}

unsigned dxbc_pixel(unsigned char *out, int motion)
{
   static const sig_element os[3] =
   {
      { "SV_Target", 0, 0, 0, 0xf, 0 },
      { "SV_Target", 1, 0, 1, 0xf, 0 },
      { "SV_Target", 2, 0, 2, 0xf, 0 }
   };
   sig_element in[5];
   unsigned i;
   /* an input's second mask is the components read */
   for (i = 0; i < 5; i++)
   {
      in[i] = between[i];
      in[i].rw = i == 0 ? (motion ? 0x4 : 0) : (i >= 3 && !motion) ? 0 : between[i].mask;
   }
   tn = 0;
   dcl_cb();
   begin(OP_DCL_SAMPLER); t[tn++] = T_SAMPLER << 12 | (1 << 20); t[tn++] = 0; end();
   begin(OP_DCL_RESOURCE | (3 << 11)); t[tn++] = T_RESOURCE << 12 | (1 << 20); t[tn++] = 0; t[tn++] = 0x5555; end();
   if (motion)
   {
      /* the position's depth, linear without perspective */
      begin(OP_DCL_INPUT_PS_SIV | (4 << 11)); dst(T_INPUT, 0, 0x4); t[tn++] = 1; end();
   }
   dcl_reg(OP_DCL_INPUT_PS | (2 << 11), T_INPUT, 1, 0x3);
   dcl_reg(OP_DCL_INPUT_PS | (2 << 11), T_INPUT, 2, 0xf);
   if (motion)
   {
      dcl_reg(OP_DCL_INPUT_PS | (2 << 11), T_INPUT, 3, 0x7);
      dcl_reg(OP_DCL_INPUT_PS | (2 << 11), T_INPUT, 4, 0x7);
   }
   dcl_reg(OP_DCL_OUTPUT, T_OUTPUT, 0, 0xf);
   if (motion)
   {
      dcl_reg(OP_DCL_OUTPUT, T_OUTPUT, 1, 0xf);
      dcl_reg(OP_DCL_OUTPUT, T_OUTPUT, 2, 0xf);
   }
   begin(OP_DCL_TEMPS); t[tn++] = 2; end();
   begin(OP_SAMPLE_B); dst(T_TEMP, 0, 0xf); src(T_INPUT, 1, SW(X, Y, X, X)); src(T_RESOURCE, 0, XYZW);
   t[tn++] = T_SAMPLER << 12 | (1 << 20); t[tn++] = 0; cb1(8, W); end();
   begin(OP_MUL); dst(T_TEMP, 0, 0xf); src(T_TEMP, 0, XYZW); src(T_INPUT, 2, XYZW); end();
   /* gone when the alpha is not above the reference */
   begin(OP_GE); dst(T_TEMP, 1, 0x1); cb1(8, Z); src1(T_TEMP, 0, W); end();
   begin(OP_DISCARD | (1 << 18)); src1(T_TEMP, 1, X); end();
   begin(OP_MOV); dst(T_OUTPUT, 0, 0xf); src(T_TEMP, 0, XYZW); end();
   if (motion)
   {
      /* r1.xy = before.xy / before.z, r1.zw = now.xy / now.z */
      begin(OP_DIV); dst(T_TEMP, 1, 0x3); src(T_INPUT, 4, SW(X, Y, X, X)); src(T_INPUT, 4, SW(Z, Z, Z, Z)); end();
      begin(OP_DIV); dst(T_TEMP, 1, 0xc); src(T_INPUT, 3, SW(X, X, X, Y)); src(T_INPUT, 3, SW(Z, Z, Z, Z)); end();
      begin(OP_ADD); dst(T_TEMP, 1, 0x3); src(T_TEMP, 1, SW(X, Y, X, X)); src(T_TEMP, 1, SW(Z, W, Z, Z) | NEG); end();
      /* scaled and offset by the batch, so that what is blended leaves
       * the motion behind it as it is */
      begin(OP_MAD); dst(T_OUTPUT, 1, 0x3); src(T_TEMP, 1, SW(X, Y, X, X)); cb(9, SW(X, X, X, X)); cb(9, SW(Y, Y, Y, Y)); end();
      begin(OP_MOV); dst(T_OUTPUT, 1, 0xc); cb(9, SW(X, X, Y, Z)); end();
      /* the depth, as a picture the upscaler reads */
      begin(OP_MOV); dst(T_OUTPUT, 2, 0xf); src(T_INPUT, 0, SW(Z, Z, Z, Z)); end();
   }
   begin(OP_RET); end();
   return container(out, in, 5, os, motion ? 3 : 1, 0x00000040);
}

/* one component of a register, negated */
static void src1_neg(unsigned type, unsigned reg, unsigned comp)
{
   t[tn++] = 2 | (2 << 2) | (comp << 4) | (type << 12) | (1 << 20) | 0x80000000u;
   t[tn++] = 0x41;
   t[tn++] = reg;
}

/* the temporary a value of the shader's is in: four to a register */
#define TEMP(i) (1 + (i) / 4), ((i) & 3)

static void value(const ir_op *ops, unsigned i)
{
   if (ops[i].op == IR_NUMBER)
      imm1(ops[i].f);
   else
      src1(T_TEMP, TEMP(i));
}

/* A shader of vertex_ir.c's */
unsigned dxbc_vertex_kind(unsigned char *out, int kind)
{
   static ir_op ops[IR_MAX_OPS];
   const ir_input *inputs;
   unsigned input_count, count = vertex_ir(kind, ops, &inputs, &input_count);
   sig_element is[5], os[5];
   unsigned i;
   for (i = 0; i < input_count; i++)
   {
      is[i].name = inputs[i].name;
      is[i].index = inputs[i].index;
      is[i].sysvalue = 0;
      is[i].reg = i;
      is[i].mask = is[i].rw = (1u << inputs[i].columns) - 1;
   }
   for (i = 0; i < 5; i++)
   {
      os[i] = between[i];
      os[i].rw = 0xf & ~between[i].mask;
   }
   tn = 0;
   /* (the rows of its table are chosen as it runs: dynamicIndexed) */
   begin(OP_DCL_CONSTANT_BUFFER | (kind == VERTEX_PARTICLE ? 0 : 1 << 11));
   t[tn++] = 2 | (1 << 2) | (XYZW << 4) | (T_CB << 12) | (2 << 20);
   t[tn++] = 0;
   t[tn++] = vertex_rows[kind];
   end();
   for (i = 0; i < input_count; i++)
      dcl_reg(OP_DCL_INPUT, T_INPUT, i, is[i].mask);
   begin(OP_DCL_OUTPUT_SIV); dst(T_OUTPUT, 0, 0xf); t[tn++] = 1; end();
   for (i = 1; i < 5; i++)
      dcl_reg(OP_DCL_OUTPUT, T_OUTPUT, i, between[i].mask);
   begin(OP_DCL_TEMPS); t[tn++] = 1 + (count + 3) / 4; end();
   for (i = 0; i < count; i++)
   {
      const ir_op *o = &ops[i];
      const unsigned reg = 1 + i / 4, mask = 1u << (i & 3);
      switch (o->op)
      {
         case IR_INPUT:
            begin(OP_MOV); dst(T_TEMP, reg, mask); src1(T_INPUT, o->a, o->b); end();
            break;
         case IR_CONST:
            begin(OP_MOV); dst(T_TEMP, reg, mask); cb1(o->a, o->b); end();
            break;
         case IR_TABLE:
            begin(OP_FTOI); dst(T_TEMP, 0, 0x1); value(ops, o->a); end();
            begin(OP_MOV); dst(T_TEMP, reg, mask);
            /* cb0[r0.x + TABLE_ROW] */
            t[tn++] = 2 | (2 << 2) | (o->b << 4) | (T_CB << 12) | (2 << 20) | (3 << 25);
            t[tn++] = 0;
            t[tn++] = TABLE_ROW;
            src1(T_TEMP, 0, X);
            end();
            break;
         case IR_ADD:
            begin(OP_ADD); dst(T_TEMP, reg, mask); value(ops, o->a); value(ops, o->b); end();
            break;
         case IR_SUB:
            begin(OP_ADD); dst(T_TEMP, reg, mask); value(ops, o->a);
            if (ops[o->b].op == IR_NUMBER)
               imm1(-ops[o->b].f);
            else
               src1_neg(T_TEMP, TEMP(o->b));
            end();
            break;
         case IR_MUL:
            begin(OP_MUL); dst(T_TEMP, reg, mask); value(ops, o->a); value(ops, o->b); end();
            break;
         case IR_MAX:
            begin(OP_MAX); dst(T_TEMP, reg, mask); value(ops, o->a); value(ops, o->b); end();
            break;
         case IR_FLOOR:
            begin(OP_ROUND_NI); dst(T_TEMP, reg, mask); value(ops, o->a); end();
            break;
         case IR_ABS:
            begin(OP_MAX); dst(T_TEMP, reg, mask); value(ops, o->a); src1_neg(T_TEMP, TEMP(o->a)); end();
            break;
         case IR_LESS:
            begin(OP_LT); dst(T_TEMP, 0, 0x1); value(ops, o->a); imm1(0.0f); end();
            begin(OP_MOVC); dst(T_TEMP, reg, mask); src1(T_TEMP, 0, X); value(ops, o->b); value(ops, o->c); end();
            break;
         case IR_ROW:
            begin(OP_MOV); dst(T_TEMP, 0, 0x1); value(ops, o->a); end();
            begin(OP_MOV); dst(T_TEMP, 0, 0x2); value(ops, o->b); end();
            begin(OP_MOV); dst(T_TEMP, 0, 0x4); value(ops, o->c); end();
            begin(OP_MOV); dst(T_TEMP, 0, 0x8); imm1(1.0f); end();
            begin(OP_DP4); dst(T_TEMP, reg, mask); cb(o->d, XYZW); src(T_TEMP, 0, XYZW); end();
            break;
         case IR_OUTPUT:
            begin(OP_MOV); dst(T_OUTPUT, o->a, 1u << o->b); value(ops, o->c); end();
            break;
         default:
            break;
      }
   }
   begin(OP_RET); end();
   return container(out, is, input_count, os, 5, 0x00010040);
}
