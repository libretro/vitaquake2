/* What the vertex shaders compute: see shadergen.c. */
#include "shadergen.h"
#include "vertex_ir.h"

const unsigned vertex_rows[VERTEX_KINDS] = { 10, 78, 58, 14 };

/* as they are asked for, before they are put in order */
#define RAW_OPS 1024
static ir_op ops[RAW_OPS];
static unsigned count;
static ir_op *made;
static unsigned made_count, made_as[RAW_OPS];

static unsigned put(unsigned op, unsigned a, unsigned b, unsigned c)
{
   if (count + 1 >= RAW_OPS)
   {
      fprintf(stderr, "shadergen: a vertex shader of too many operations\n");
      exit(1);
   }
   ops[count].op = op;
   ops[count].a = a;
   ops[count].b = b;
   ops[count].c = c;
   return count++;
}

static unsigned number(float f)
{
   ops[count].f = f;
   return put(IR_NUMBER, 0, 0, 0);
}

static unsigned input(unsigned i, unsigned c) { return put(IR_INPUT, i, c, 0); }
static unsigned row(unsigned r, unsigned c) { return put(IR_CONST, r, c, 0); }
static unsigned add(unsigned a, unsigned b) { return put(IR_ADD, a, b, 0); }
static unsigned sub(unsigned a, unsigned b) { return put(IR_SUB, a, b, 0); }
static unsigned mul(unsigned a, unsigned b) { return put(IR_MUL, a, b, 0); }
static unsigned larger(unsigned a, unsigned b) { return put(IR_MAX, a, b, 0); }
static unsigned whole(unsigned a) { return put(IR_FLOOR, a, 0, 0); }
static void output(unsigned o, unsigned c, unsigned v) { put(IR_OUTPUT, o, c, v); }

static unsigned dot_row(unsigned r, const unsigned *p)
{
   ops[count].d = r;
   return put(IR_ROW, p[0], p[1], p[2]);
}

/* number @i, whole, of the table: four to a row */
static unsigned table(unsigned i)
{
   unsigned zero = number(0.0f), one = number(1.0f);
   unsigned r = whole(mul(i, number(0.25f)));
   unsigned c = sub(i, mul(r, number(4.0f)));
   unsigned sum = 0, k;
   for (k = 0; k < 4; k++)
   {
      unsigned off = put(IR_ABS, sub(c, number((float)k)), 0, 0);
      unsigned v = mul(put(IR_TABLE, r, k, 0), larger(sub(one, off), zero));
      sum = k ? add(sum, v) : v;
   }
   return sum;
}

/* a colour as the CPU packs it: held to 0..1, in 255ths */
static unsigned packed(unsigned v)
{
   unsigned one = number(1.0f), over;
   v = larger(v, number(0.0f));
   over = sub(one, v);
   v = put(IR_LESS, over, one, v);
   v = whole(add(mul(v, number(255.0f)), number(0.5f)));
   return mul(v, number(1.0f / 255.0f));
}

/* the outputs all of them have (shadergen.c); @was: where the vertex was */
static void finish(const unsigned *p, const unsigned *was, const unsigned *uv, const unsigned *colour)
{
   unsigned clip[4], jx, jy, i;
   for (i = 0; i < 4; i++)
      clip[i] = dot_row(i, p);
   jx = sub(clip[0], mul(row(8, 0), clip[3]));
   jy = sub(clip[1], mul(row(8, 1), clip[3]));
   for (i = 0; i < 4; i++)
      output(0, i, clip[i]);
   for (i = 0; i < 2; i++)
      output(1, i, uv[i]);
   for (i = 0; i < 4; i++)
      output(2, i, colour[i]);
   output(3, 0, jx);
   output(3, 1, jy);
   output(3, 2, clip[3]);
   output(4, 0, dot_row(4, was));
   output(4, 1, dot_row(5, was));
   output(4, 2, dot_row(7, was));
}

/* how far the warp takes a coordinate, by the other one */
static unsigned warp_of(unsigned o)
{
   unsigned zero = number(0.0f);
   unsigned x = mul(o, number(5.09295818f)); /* 0.125 * 256 / (2 pi) */
   unsigned at = add(x, row(10, 1));
   /* (cut towards nought, as C makes an integer) */
   unsigned up = sub(zero, whole(sub(zero, at)));
   unsigned i = put(IR_LESS, add(x, row(10, 2)), up, whole(at));
   i = sub(i, mul(whole(mul(i, number(1.0f / 256.0f))), number(256.0f)));
   return mul(table(i), row(10, 0));
}

static void warp(void)
{
   unsigned p[3], uv[2], colour[4], s, t, i;
   for (i = 0; i < 3; i++)
      p[i] = input(0, i);
   s = input(1, 0);
   t = input(1, 1);
   uv[0] = mul(add(add(s, warp_of(t)), row(10, 3)), row(12, 0));
   uv[1] = mul(add(t, warp_of(s)), row(12, 0));
   for (i = 0; i < 4; i++)
      colour[i] = row(11, i);
   finish(p, p, uv, colour);
}

static void model(void)
{
   unsigned p[3], was[3], uv[2], colour[4], light, i;
   for (i = 0; i < 3; i++)
   {
      p[i] = add(add(row(10, i), mul(input(2, i), row(12, i))), mul(input(1, i), row(11, i)));
      was[i] = add(add(row(55, i), mul(input(4, i), row(57, i))), mul(input(3, i), row(56, i)));
   }
   light = table(whole(add(mul(input(1, 3), number(255.0f)), number(0.5f))));
   for (i = 0; i < 3; i++)
      colour[i] = packed(mul(light, row(13, i)));
   colour[3] = row(10, 3);
   for (i = 0; i < 2; i++)
      uv[i] = input(0, i);
   finish(p, was, uv, colour);
}

static void particle(void)
{
   unsigned p[3], uv[2], colour[4], corner[2], one, away = 0, i;
   for (i = 0; i < 2; i++)
      corner[i] = input(0, i);
   for (i = 0; i < 3; i++)
      p[i] = input(1, i);
   for (i = 0; i < 3; i++)
   {
      unsigned v = mul(sub(p[i], row(13, i)), row(12, i));
      away = i ? add(away, v) : v;
   }
   one = number(1.0f);
   away = put(IR_LESS, sub(away, number(20.0f)), one, add(one, mul(away, number(0.004f))));
   for (i = 0; i < 3; i++)
   {
      unsigned reach = add(mul(corner[0], row(10, i)), mul(corner[1], row(11, i)));
      p[i] = add(p[i], mul(reach, away));
   }
   for (i = 0; i < 2; i++)
      uv[i] = add(corner[i], number(0.0625f));
   for (i = 0; i < 4; i++)
      colour[i] = input(2, i);
   finish(p, p, uv, colour);
}

/* Operation @i and before it what it takes, each once. What order the
 * functions above were called in is the compiler's choice, where one is
 * another's argument; this order is not. */
static unsigned settle(unsigned i)
{
   ir_op o;
   unsigned k;
   if (made_as[i])
      return made_as[i] - 1;
   o = ops[i];
   if (o.op >= IR_TABLE && o.op != IR_NUMBER && o.op != IR_OUTPUT)
   {
      o.a = settle(o.a);
      if (o.op != IR_TABLE && o.op != IR_FLOOR && o.op != IR_ABS)
         o.b = settle(o.b);
      if (o.op == IR_LESS || o.op == IR_ROW)
         o.c = settle(o.c);
   }
   else if (o.op == IR_OUTPUT)
      o.c = settle(o.c);
   for (k = 0; k < made_count; k++)
      if (!memcmp(&made[k], &o, sizeof(o)))
         break;
   if (k == made_count)
   {
      if (made_count == IR_MAX_OPS)
      {
         fprintf(stderr, "shadergen: a vertex shader of too many operations\n");
         exit(1);
      }
      made[made_count++] = o;
   }
   made_as[i] = k + 1;
   return k;
}

unsigned vertex_ir(int kind, ir_op *out, const ir_input **inputs, unsigned *input_count)
{
   static const ir_input in_warp[2] = { { "POSITION", 0, 3 }, { "TEXCOORD", 0, 2 } };
   static const ir_input in_model[5] =
   {
      { "TEXCOORD", 0, 2 }, { "POSE", 0, 4 }, { "POSE", 1, 4 }, { "POSE", 2, 4 }, { "POSE", 3, 4 }
   };
   static const ir_input in_particle[3] = { { "TEXCOORD", 0, 2 }, { "POSITION", 0, 3 }, { "COLOR", 0, 4 } };
   unsigned i;
   made = out;
   made_count = count = 0;
   memset(ops, 0, sizeof(ops));
   memset(made_as, 0, sizeof(made_as));
   memset(out, 0, IR_MAX_OPS * sizeof(*out));
   if (kind == VERTEX_WARP)
   {
      *inputs = in_warp;
      *input_count = 2;
      warp();
   }
   else if (kind == VERTEX_MODEL)
   {
      *inputs = in_model;
      *input_count = 5;
      model();
   }
   else
   {
      *inputs = in_particle;
      *input_count = 3;
      particle();
   }
   for (i = 0; i < count; i++)
      if (ops[i].op == IR_OUTPUT)
         settle(i);
   return made_count;
}
