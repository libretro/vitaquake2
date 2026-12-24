/* The Direct3D 12 renderer's two shaders as DXIL: an LLVM 3.7 bitcode
 * module of dx.op calls with its metadata, and the container parts the
 * runtime reads beside it (signatures, pipeline state validation), for
 * shader model 6.0. See shadergen.c for what they compute. */
#include "shadergen.h"
#include "vertex_ir.h"

/* --- the bitstream --- */

static unsigned char *bs;
static unsigned bs_bits;
#define ABBREV_WIDTH 3

static void bits(uint32_t v, unsigned n)
{
   unsigned i;
   for (i = 0; i < n; i++, bs_bits++)
   {
      if (!(bs_bits & 7))
         bs[bs_bits >> 3] = 0;
      if ((v >> i) & 1)
         bs[bs_bits >> 3] |= (unsigned char)(1u << (bs_bits & 7));
   }
}

static void vbr(unsigned long v, unsigned n)
{
   unsigned long hi = 1ul << (n - 1);
   while (v >= hi)
   {
      bits((uint32_t)((v & (hi - 1)) | hi), n);
      v >>= n - 1;
   }
   bits((uint32_t)v, n);
}

static void align32(void)
{
   while (bs_bits & 31)
      bits(0, 1);
}

static unsigned block_enter(unsigned id)
{
   unsigned at;
   bits(1, ABBREV_WIDTH);
   vbr(id, 8);
   vbr(ABBREV_WIDTH, 4);
   align32();
   at = bs_bits >> 3;
   bits(0, 32);
   return at;
}

static void block_exit(unsigned at)
{
   unsigned words;
   bits(0, ABBREV_WIDTH);
   align32();
   words = ((bs_bits >> 3) - at - 4) / 4;
   bs[at] = (unsigned char)words;
   bs[at + 1] = (unsigned char)(words >> 8);
   bs[at + 2] = (unsigned char)(words >> 16);
   bs[at + 3] = (unsigned char)(words >> 24);
}

static void record(unsigned code, unsigned count, const unsigned long *ops)
{
   unsigned i;
   bits(3, ABBREV_WIDTH);
   vbr(code, 6);
   vbr(count, 6);
   for (i = 0; i < count; i++)
      vbr(ops[i], 6);
}

static void rec(unsigned code, unsigned count, ...)
{
   unsigned long ops[32];
   va_list ap;
   unsigned i;
   va_start(ap, count);
   for (i = 0; i < count; i++)
      ops[i] = va_arg(ap, unsigned long);
   va_end(ap);
   record(code, count, ops);
}

static void rec_string(unsigned code, int has_first, unsigned long first, const char *s)
{
   unsigned long ops[96];
   unsigned n = 0;
   if (has_first)
      ops[n++] = first;
   for (; *s; s++)
      ops[n++] = (unsigned char)*s;
   record(code, n, ops);
}

/* --- the module --- */

enum { BLOCK_MODULE = 8, BLOCK_PARAMATTR = 9, BLOCK_PARAMATTR_GROUP = 10, BLOCK_CONSTANTS = 11, BLOCK_FUNCTION = 12,
   BLOCK_VALUE_SYMTAB = 14, BLOCK_METADATA = 15, BLOCK_TYPE = 17 };
enum { K_INT, K_FLOAT, K_UNDEF, K_NULL };
enum { ATTR_NOUNWIND = 18, ATTR_READNONE = 20, ATTR_READONLY = 21 };
/* attribute lists */
enum { A_READNONE = 1, A_NOUNWIND = 2, A_READONLY = 3 };

typedef struct constant
{
   unsigned type, kind;
   uint32_t value;
} constant;

typedef struct function
{
   const char *name;
   unsigned type, attrs;
   int used;
} function;

static int pass;
/* which vertex shader (vertex_ir.h) */
static int vertex_kind;
static unsigned type_count, type_total;
static constant pool[160];
static unsigned pool_count, pool_total;
static function functions[12];
static unsigned function_count;
static unsigned md_count;
static unsigned value_next;

/* types every shader has, by the order they are made in */
static unsigned t_void, t_float, t_i32, t_i8, t_i1, t_md, t_i8p, t_handle, t_cbret, t_resret;
static unsigned t_fn_main, t_fn_main_p, t_fn_load, t_fn_store, t_fn_handle, t_fn_cbload, t_fn_sample, t_fn_discard, t_fn_dot4, t_fn_unary, t_fn_binary;
static unsigned t_v4, t_arr, t_cb, t_cb_p, t_sampler, t_sampler_p, t_mips, t_tex, t_tex_p;

static unsigned type(unsigned code, unsigned count, ...)
{
   unsigned long ops[16];
   va_list ap;
   unsigned i;
   va_start(ap, count);
   for (i = 0; i < count; i++)
      ops[i] = va_arg(ap, unsigned long);
   va_end(ap);
   if (pass)
      record(code, count, ops);
   return type_count++;
}

static unsigned type_struct(const char *name, unsigned count, ...)
{
   unsigned long ops[8];
   va_list ap;
   unsigned i;
   ops[0] = 0;
   va_start(ap, count);
   for (i = 0; i < count; i++)
      ops[1 + i] = va_arg(ap, unsigned long);
   va_end(ap);
   if (pass)
   {
      rec_string(19, 0, 0, name);
      record(20, count + 1, ops);
   }
   return type_count++;
}

#define UL(x) ((unsigned long)(x))

static void types(int pixel)
{
   type_count = 0;
   t_void = type(2, 0);
   t_float = type(3, 0);
   t_i32 = type(7, 1, UL(32));
   t_i8 = type(7, 1, UL(8));
   t_i1 = type(7, 1, UL(1));
   t_md = type(16, 0);
   t_i8p = type(8, 2, UL(t_i8), UL(0));
   t_handle = type_struct("dx.types.Handle", 1, UL(t_i8p));
   t_cbret = type_struct("dx.types.CBufRet.f32", 4, UL(t_float), UL(t_float), UL(t_float), UL(t_float));
   t_fn_main = type(21, 2, UL(0), UL(t_void));
   t_fn_main_p = type(8, 2, UL(t_fn_main), UL(0));
   t_fn_load = type(21, 7, UL(0), UL(t_float), UL(t_i32), UL(t_i32), UL(t_i32), UL(t_i8), UL(t_i32));
   t_fn_store = type(21, 7, UL(0), UL(t_void), UL(t_i32), UL(t_i32), UL(t_i32), UL(t_i8), UL(t_float));
   t_fn_handle = type(21, 7, UL(0), UL(t_handle), UL(t_i32), UL(t_i8), UL(t_i32), UL(t_i32), UL(t_i1));
   t_fn_cbload = type(21, 5, UL(0), UL(t_cbret), UL(t_i32), UL(t_handle), UL(t_i32));
   t_v4 = type(12, 2, UL(4), UL(t_float));
   t_arr = type(11, 2, UL(vertex_rows[pixel ? VERTEX_BASE : vertex_kind]), UL(t_v4));
   t_cb = type_struct("cb", 1, UL(t_arr));
   t_cb_p = type(8, 2, UL(t_cb), UL(0));
   if (pixel)
   {
      t_resret = type_struct("dx.types.ResRet.f32", 5, UL(t_float), UL(t_float), UL(t_float), UL(t_float), UL(t_i32));
      t_fn_sample = type(21, 14, UL(0), UL(t_resret), UL(t_i32), UL(t_handle), UL(t_handle), UL(t_float), UL(t_float),
            UL(t_float), UL(t_float), UL(t_i32), UL(t_i32), UL(t_i32), UL(t_float), UL(t_float));
      t_fn_discard = type(21, 4, UL(0), UL(t_void), UL(t_i32), UL(t_i1));
      t_sampler = type_struct("struct.SamplerState", 1, UL(t_i32));
      t_sampler_p = type(8, 2, UL(t_sampler), UL(0));
      t_mips = type_struct("class.Texture2D<vector<float, 4> >::mips_type", 1, UL(t_i32));
      t_tex = type_struct("class.Texture2D<vector<float, 4> >", 2, UL(t_v4), UL(t_mips));
      t_tex_p = type(8, 2, UL(t_tex), UL(0));
   }
   else
   {
      t_fn_dot4 = type(21, 11, UL(0), UL(t_float), UL(t_i32), UL(t_float), UL(t_float), UL(t_float), UL(t_float),
            UL(t_float), UL(t_float), UL(t_float), UL(t_float));
      if (vertex_kind == VERTEX_MODEL || vertex_kind == VERTEX_WARP)
      {
         t_fn_unary = type(21, 4, UL(0), UL(t_float), UL(t_i32), UL(t_float));
         t_fn_binary = type(21, 5, UL(0), UL(t_float), UL(t_i32), UL(t_float), UL(t_float));
      }
   }
}

/* the value id of a constant: the same in both passes, as both ask for
 * the same constants in the same order */
static unsigned constant_id(unsigned ty, unsigned kind, uint32_t value)
{
   unsigned i;
   for (i = 0; i < pool_count; i++)
      if (pool[i].type == ty && pool[i].kind == kind && pool[i].value == value)
         return function_count + i;
   pool[pool_count].type = ty;
   pool[pool_count].kind = kind;
   pool[pool_count].value = value;
   return function_count + pool_count++;
}

static unsigned c_i32(unsigned v) { return constant_id(t_i32, K_INT, v); }
static unsigned c_i8(unsigned v) { return constant_id(t_i8, K_INT, v); }
static unsigned c_false(void) { return constant_id(t_i1, K_INT, 0); }
static unsigned c_float(float f)
{
   uint32_t u;
   memcpy(&u, &f, 4);
   return constant_id(t_float, K_FLOAT, u);
}

static unsigned declare(const char *name, unsigned ty, unsigned attrs)
{
   functions[function_count].name = name;
   functions[function_count].type = ty;
   functions[function_count].attrs = attrs;
   return function_count++;
}

/* --- metadata: ids count from 0; a node's operand is id + 1, 0 null --- */

static unsigned md_string(const char *s)
{
   if (pass)
      rec_string(1, 0, 0, s);
   return ++md_count;
}

static unsigned md_value(unsigned ty, unsigned value)
{
   if (pass)
      rec(2, 2, UL(ty), UL(value));
   return ++md_count;
}

static unsigned md_i32(unsigned v) { return md_value(t_i32, c_i32(v)); }
static unsigned md_i8(unsigned v) { return md_value(t_i8, c_i8(v)); }

static unsigned md_node(unsigned count, ...)
{
   unsigned long ops[16];
   va_list ap;
   unsigned i;
   va_start(ap, count);
   for (i = 0; i < count; i++)
      ops[i] = va_arg(ap, unsigned long);
   va_end(ap);
   if (pass)
      record(3, count, ops);
   return ++md_count;
}

static void md_named(const char *name, unsigned node)
{
   if (pass)
   {
      rec_string(4, 0, 0, name);
      rec(10, 1, UL(node - 1));
   }
}

typedef struct sig_element
{
   const char *name;
   unsigned index, kind, interp, cols, sysvalue;
} sig_element;

static unsigned md_signature(const sig_element *e, unsigned count)
{
   unsigned long nodes[8];
   unsigned i;
   for (i = 0; i < count; i++)
   {
      unsigned id = md_i32(i), name = md_string(e[i].name), type9 = md_i8(9), kind = md_i8(e[i].kind);
      unsigned indices = md_node(1, UL(md_i32(e[i].index)));
      unsigned interp = md_i8(e[i].interp), rows = md_i32(1), cols = md_i8(e[i].cols);
      unsigned row = md_i32(i), col = md_i8(0);
      nodes[i] = md_node(11, UL(id), UL(name), UL(type9), UL(kind), UL(indices), UL(interp), UL(rows), UL(cols),
            UL(row), UL(col), UL(0));
   }
   if (pass)
      record(3, count, nodes);
   return ++md_count;
}

/* --- instructions --- */

static void call_ops(unsigned fn, unsigned count, const unsigned *args)
{
   unsigned long ops[20];
   unsigned i;
   ops[0] = 0;
   ops[1] = 1ul << 15; /* the callee's type follows */
   ops[2] = functions[fn].type;
   ops[3] = value_next - fn;
   for (i = 0; i < count; i++)
      ops[4 + i] = value_next - args[i];
   if (pass)
      record(34, count + 4, ops);
}

static unsigned call(unsigned fn, unsigned count, ...)
{
   unsigned args[16];
   va_list ap;
   unsigned i;
   va_start(ap, count);
   for (i = 0; i < count; i++)
      args[i] = va_arg(ap, unsigned);
   va_end(ap);
   call_ops(fn, count, args);
   return value_next++;
}

static void call_void(unsigned fn, unsigned count, ...)
{
   unsigned args[16];
   va_list ap;
   unsigned i;
   va_start(ap, count);
   for (i = 0; i < count; i++)
      args[i] = va_arg(ap, unsigned);
   va_end(ap);
   call_ops(fn, count, args);
}

static unsigned extract(unsigned v, unsigned i)
{
   if (pass)
      rec(26, 2, UL(value_next - v), UL(i));
   return value_next++;
}

enum { BIN_ADD = 0, BIN_SUB = 1, BIN_MUL = 2, BIN_DIV = 4 };

static unsigned binop(unsigned opcode, unsigned a, unsigned b)
{
   if (pass)
      rec(2, 3, UL(value_next - a), UL(value_next - b), UL(opcode));
   return value_next++;
}

/* --- the two shaders --- */

static unsigned f_main, f_load, f_store, f_handle, f_cbload, f_sample, f_discard, f_dot4, f_unary, f_binary;

static const sig_element sig_vertex[3] =
{
   { "POSITION", 0, 0, 0, 3, 0 },
   { "COLOR", 0, 0, 0, 4, 0 },
   { "TEXCOORD", 0, 0, 0, 2, 0 }
};
/* the vertex shader's: those, or a kind's own */
static sig_element sig_inputs[5];
static unsigned sig_input_count;
static const sig_element sig_between[5] =
{
   { "SV_Position", 0, 3, 4, 4, 1 },
   { "TEXCOORD", 0, 0, 2, 2, 0 },
   { "COLOR", 0, 0, 2, 4, 0 },
   { "TEXCOORD", 1, 0, 2, 3, 0 },
   { "TEXCOORD", 2, 0, 2, 3, 0 }
};
static const sig_element sig_target[3] =
{
   { "SV_Target", 0, 16, 0, 4, 64 },
   { "SV_Target", 1, 16, 0, 4, 64 },
   { "SV_Target", 2, 16, 0, 4, 64 }
};

static unsigned load(unsigned sig, unsigned col)
{
   return call(f_load, 5, c_i32(4), c_i32(sig), c_i32(0), c_i8(col), constant_id(t_i32, K_UNDEF, 0));
}

static void store(unsigned sig, unsigned col, unsigned v)
{
   call_void(f_store, 5, c_i32(5), c_i32(sig), c_i32(0), c_i8(col), v);
}

static void body_vertex(void)
{
   unsigned h, p[3], col[4], uv[2], d[8], m, i, k, jx, jy;
   h = call(f_handle, 5, c_i32(57), c_i8(2), c_i32(0), c_i32(0), c_false());
   for (i = 0; i < 3; i++)
      p[i] = load(0, i);
   for (i = 0; i < 4; i++)
      col[i] = load(1, i);
   for (i = 0; i < 2; i++)
      uv[i] = load(2, i);
   for (i = 0; i < 8; i++)
   {
      unsigned r, c[4];
      d[i] = 0;
      if (i == 6)
         continue;
      r = call(f_cbload, 3, c_i32(59), h, c_i32(i));
      for (k = 0; k < 4; k++)
         c[k] = extract(r, k);
      d[i] = call(f_dot4, 9, c_i32(56), c[0], c[1], c[2], c[3], p[0], p[1], p[2], c_float(1.0f));
   }
   m = call(f_cbload, 3, c_i32(59), h, c_i32(8));
   jx = extract(m, 0);
   jy = extract(m, 1);
   jx = binop(BIN_MUL, jx, d[3]);
   jy = binop(BIN_MUL, jy, d[3]);
   jx = binop(BIN_SUB, d[0], jx);
   jy = binop(BIN_SUB, d[1], jy);
   for (i = 0; i < 4; i++)
      store(0, i, d[i]);
   store(1, 0, uv[0]);
   store(1, 1, uv[1]);
   for (i = 0; i < 4; i++)
      store(2, i, col[i]);
   store(3, 0, jx);
   store(3, 1, jy);
   store(3, 2, d[3]);
   store(4, 0, d[4]);
   store(4, 1, d[5]);
   store(4, 2, d[7]);
}

/* A shader of vertex_ir.c's */
static void body_vertex_kind(void)
{
   static ir_op ops[IR_MAX_OPS];
   static unsigned v[IR_MAX_OPS];
   const ir_input *inputs;
   unsigned input_count, count = vertex_ir(vertex_kind, ops, &inputs, &input_count);
   unsigned h, i, k, r, c[4];
   h = call(f_handle, 5, c_i32(57), c_i8(2), c_i32(0), c_i32(0), c_false());
   for (i = 0; i < count; i++)
   {
      const ir_op *o = &ops[i];
      switch (o->op)
      {
         case IR_INPUT:  v[i] = load(o->a, o->b); break;
         case IR_NUMBER: v[i] = c_float(o->f); break;
         case IR_CONST:
         case IR_TABLE:
            if (o->op == IR_CONST)
               r = c_i32(o->a);
            else
            {
               unsigned base = c_i32(TABLE_ROW);
               /* cast: fptosi */
               if (pass)
                  rec(3, 3, UL(value_next - v[o->a]), UL(t_i32), UL(4));
               r = value_next++;
               r = binop(BIN_ADD, r, base);
            }
            r = call(f_cbload, 3, c_i32(59), h, r);
            v[i] = extract(r, o->b);
            break;
         case IR_ADD:   v[i] = binop(BIN_ADD, v[o->a], v[o->b]); break;
         case IR_SUB:   v[i] = binop(BIN_SUB, v[o->a], v[o->b]); break;
         case IR_MUL:   v[i] = binop(BIN_MUL, v[o->a], v[o->b]); break;
         case IR_MAX:   v[i] = call(f_binary, 3, c_i32(35), v[o->a], v[o->b]); break;
         case IR_FLOOR: v[i] = call(f_unary, 2, c_i32(27), v[o->a]); break;
         case IR_ABS:   v[i] = call(f_unary, 2, c_i32(6), v[o->a]); break;
         case IR_LESS:
            k = c_float(0.0f);
            /* fcmp olt, select */
            if (pass)
               rec(28, 3, UL(value_next - v[o->a]), UL(value_next - k), UL(4));
            r = value_next++;
            if (pass)
               rec(29, 3, UL(value_next - v[o->b]), UL(value_next - v[o->c]), UL(value_next - r));
            v[i] = value_next++;
            break;
         case IR_ROW:
            r = call(f_cbload, 3, c_i32(59), h, c_i32(o->d));
            for (k = 0; k < 4; k++)
               c[k] = extract(r, k);
            v[i] = call(f_dot4, 9, c_i32(56), c[0], c[1], c[2], c[3], v[o->a], v[o->b], v[o->c], c_float(1.0f));
            break;
         case IR_OUTPUT:
            store(o->a, o->b, v[o->c]);
            break;
         default:
            break;
      }
   }
}

static void body_pixel(int motion)
{
   unsigned tex, samp, h, uv[2], col[4], now[3], before[3], m, bias, ref, s, c[4], cond, i, mx, my, a, b;
   unsigned undef_f = constant_id(t_float, K_UNDEF, 0), undef_i = constant_id(t_i32, K_UNDEF, 0);
   tex = call(f_handle, 5, c_i32(57), c_i8(0), c_i32(0), c_i32(0), c_false());
   samp = call(f_handle, 5, c_i32(57), c_i8(3), c_i32(0), c_i32(0), c_false());
   h = call(f_handle, 5, c_i32(57), c_i8(2), c_i32(0), c_i32(0), c_false());
   for (i = 0; i < 2; i++)
      uv[i] = load(1, i);
   for (i = 0; i < 4; i++)
      col[i] = load(2, i);
   for (i = 0; i < 3 && motion; i++)
      now[i] = load(3, i);
   for (i = 0; i < 3 && motion; i++)
      before[i] = load(4, i);
   m = call(f_cbload, 3, c_i32(59), h, c_i32(8));
   bias = extract(m, 3);
   ref = extract(m, 2);
   s = call(f_sample, 12, c_i32(61), tex, samp, uv[0], uv[1], undef_f, undef_f, c_i32(0), c_i32(0), undef_i, bias, undef_f);
   for (i = 0; i < 4; i++)
      c[i] = extract(s, i);
   for (i = 0; i < 4; i++)
      c[i] = binop(BIN_MUL, c[i], col[i]);
   /* fcmp ole: gone when the alpha is not above the reference */
   if (pass)
      rec(28, 3, UL(value_next - c[3]), UL(value_next - ref), UL(5));
   cond = value_next++;
   call_void(f_discard, 2, c_i32(82), cond);
   if (!motion)
   {
      for (i = 0; i < 4; i++)
         store(0, i, c[i]);
      return;
   }
   a = binop(BIN_DIV, before[0], before[2]);
   b = binop(BIN_DIV, now[0], now[2]);
   mx = binop(BIN_SUB, a, b);
   a = binop(BIN_DIV, before[1], before[2]);
   b = binop(BIN_DIV, now[1], now[2]);
   my = binop(BIN_SUB, a, b);
   for (i = 0; i < 4; i++)
      store(0, i, c[i]);
   /* scaled and offset by the batch, so that what is blended leaves the
    * motion behind it as it is */
   m = call(f_cbload, 3, c_i32(59), h, c_i32(9));
   a = extract(m, 0);
   b = extract(m, 1);
   ref = extract(m, 2);
   mx = binop(BIN_MUL, mx, a);
   my = binop(BIN_MUL, my, a);
   mx = binop(BIN_ADD, mx, b);
   my = binop(BIN_ADD, my, b);
   store(1, 0, mx);
   store(1, 1, my);
   store(1, 2, b);
   store(1, 3, ref);
   /* the depth, as a picture the upscaler reads */
   a = load(0, 2);
   for (i = 0; i < 4; i++)
      store(2, i, a);
}

static void metadata(int pixel, int motion)
{
   unsigned version, model, resources, cb_list, tex_list = 0, samp_list = 0, entry, sigs, in, os;
   md_count = 0;
   version = md_node(2, UL(md_i32(1)), UL(md_i32(0)));
   {
      unsigned name = md_string(pixel ? "ps" : "vs"), major = md_i32(6), minor = md_i32(0);
      model = md_node(3, UL(name), UL(major), UL(minor));
   }
   {
      unsigned id = md_i32(0), sym = md_value(t_cb_p, constant_id(t_cb_p, K_UNDEF, 0)), name = md_string("cb");
      unsigned space = md_i32(0), lower = md_i32(0), range = md_i32(1), size = md_i32(16 * vertex_rows[pixel ? VERTEX_BASE : vertex_kind]);
      cb_list = md_node(1, UL(md_node(8, UL(id), UL(sym), UL(name), UL(space), UL(lower), UL(range), UL(size), UL(0))));
   }
   if (pixel)
   {
      unsigned id = md_i32(0), sym = md_value(t_tex_p, constant_id(t_tex_p, K_UNDEF, 0)), name = md_string("tex");
      unsigned space = md_i32(0), lower = md_i32(0), range = md_i32(1), shape = md_i32(2), samples = md_i32(0);
      unsigned tag = md_i32(0), comp = md_i32(9);
      unsigned extra = md_node(2, UL(tag), UL(comp));
      tex_list = md_node(1, UL(md_node(9, UL(id), UL(sym), UL(name), UL(space), UL(lower), UL(range), UL(shape), UL(samples), UL(extra))));
      id = md_i32(0);
      sym = md_value(t_sampler_p, constant_id(t_sampler_p, K_UNDEF, 0));
      name = md_string("samp");
      space = md_i32(0);
      lower = md_i32(0);
      range = md_i32(1);
      shape = md_i32(0);
      samp_list = md_node(1, UL(md_node(8, UL(id), UL(sym), UL(name), UL(space), UL(lower), UL(range), UL(shape), UL(0))));
   }
   resources = md_node(4, UL(tex_list), UL(0), UL(cb_list), UL(samp_list));
   if (pixel)
   {
      in = md_signature(sig_between, 5);
      os = md_signature(sig_target, motion ? 3 : 1);
   }
   else
   {
      in = md_signature(sig_inputs, sig_input_count);
      os = md_signature(sig_between, 5);
   }
   sigs = md_node(3, UL(in), UL(os), UL(0));
   {
      unsigned fn = md_value(t_fn_main_p, f_main), name = md_string("main");
      entry = md_node(5, UL(fn), UL(name), UL(sigs), UL(resources), UL(0));
   }
   md_named("dx.version", version);
   md_named("dx.valver", version);
   md_named("dx.shaderModel", model);
   md_named("dx.resources", resources);
   md_named("dx.entryPoints", entry);
}

static void declarations(int pixel)
{
   function_count = 0;
   f_main = declare("main", t_fn_main, 0);
   f_load = declare("dx.op.loadInput.f32", t_fn_load, A_READNONE);
   f_store = declare("dx.op.storeOutput.f32", t_fn_store, A_NOUNWIND);
   f_handle = declare("dx.op.createHandle", t_fn_handle, A_READONLY);
   f_cbload = declare("dx.op.cbufferLoadLegacy.f32", t_fn_cbload, A_READONLY);
   if (pixel)
   {
      f_sample = declare("dx.op.sampleBias.f32", t_fn_sample, A_READONLY);
      f_discard = declare("dx.op.discard", t_fn_discard, A_NOUNWIND);
   }
   else
   {
      f_dot4 = declare("dx.op.dot4.f32", t_fn_dot4, A_READNONE);
      /* (those with a table) */
      if (vertex_kind == VERTEX_MODEL || vertex_kind == VERTEX_WARP)
      {
         f_unary = declare("dx.op.unary.f32", t_fn_unary, A_READNONE);
         f_binary = declare("dx.op.binary.f32", t_fn_binary, A_READNONE);
      }
   }
}

static unsigned module(unsigned char *out, int pixel, int motion)
{
   unsigned m, b, i;
   pool_count = 0;
   for (pass = 0; pass < 2; pass++)
   {
      bs = out;
      bs_bits = 0;
      bits('B', 8);
      bits('C', 8);
      bits(0xc0, 8);
      bits(0xde, 8);
      /* (the outermost abbreviation width is 2) */
      bits(1, 2);
      vbr(BLOCK_MODULE, 8);
      vbr(ABBREV_WIDTH, 4);
      align32();
      m = bs_bits >> 3;
      bits(0, 32);
      rec(1, 1, UL(1));

      b = block_enter(BLOCK_PARAMATTR_GROUP);
      rec(3, 6, UL(A_READNONE), UL(0xffffffffu), UL(0), UL(ATTR_NOUNWIND), UL(0), UL(ATTR_READNONE));
      rec(3, 4, UL(A_NOUNWIND), UL(0xffffffffu), UL(0), UL(ATTR_NOUNWIND));
      rec(3, 6, UL(A_READONLY), UL(0xffffffffu), UL(0), UL(ATTR_NOUNWIND), UL(0), UL(ATTR_READONLY));
      block_exit(b);
      b = block_enter(BLOCK_PARAMATTR);
      rec(2, 1, UL(A_READNONE));
      rec(2, 1, UL(A_NOUNWIND));
      rec(2, 1, UL(A_READONLY));
      block_exit(b);

      b = block_enter(BLOCK_TYPE);
      rec(1, 1, UL(type_total));
      types(pixel);
      type_total = type_count;
      block_exit(b);

      rec_string(2, 0, 0, "dxil-ms-dx");
      rec_string(3, 0, 0, "e-m:e-p:32:32-i1:32-i8:32-i16:32-i32:32-i64:64-f16:32-f32:32-f64:64-n8:16:32:64");
      declarations(pixel);
      for (i = 0; i < function_count; i++)
         rec(8, 15, UL(functions[i].type), UL(0), UL(i ? 1 : 0), UL(0), UL(functions[i].attrs), UL(0), UL(0), UL(0),
               UL(0), UL(0), UL(0), UL(0), UL(0), UL(0), UL(0));

      /* the constants the second pass's metadata and body will ask for,
       * as the first pass collected them */
      b = block_enter(BLOCK_CONSTANTS);
      {
         unsigned last = ~0u;
         for (i = 0; i < pool_total; i++)
         {
            if (pool[i].type != last)
            {
               rec(1, 1, UL(pool[i].type));
               last = pool[i].type;
            }
            switch (pool[i].kind)
            {
               case K_INT:   rec(4, 1, UL(pool[i].value) << 1); break;
               case K_FLOAT: rec(6, 1, UL(pool[i].value)); break;
               case K_UNDEF: rec(3, 0); break;
               default:      rec(2, 0); break;
            }
         }
      }
      block_exit(b);

      b = block_enter(BLOCK_METADATA);
      metadata(pixel, motion);
      block_exit(b);

      b = block_enter(BLOCK_VALUE_SYMTAB);
      for (i = 0; i < function_count; i++)
         rec_string(1, 1, i, functions[i].name);
      block_exit(b);

      b = block_enter(BLOCK_FUNCTION);
      rec(1, 1, UL(1));
      value_next = function_count + pool_total;
      if (pixel)
         body_pixel(motion);
      else if (vertex_kind != VERTEX_BASE)
         body_vertex_kind();
      else
         body_vertex();
      rec(10, 0);
      block_exit(b);

      bits(0, ABBREV_WIDTH);
      align32();
      i = ((bs_bits >> 3) - m - 4) / 4;
      out[m] = (unsigned char)i;
      out[m + 1] = (unsigned char)(i >> 8);
      out[m + 2] = (unsigned char)(i >> 16);
      out[m + 3] = (unsigned char)(i >> 24);
      pool_total = pool_count;
   }
   return bs_bits >> 3;
}

/* --- the container --- */

static unsigned char *cp;

static void c32(uint32_t v)
{
   cp[0] = (unsigned char)v;
   cp[1] = (unsigned char)(v >> 8);
   cp[2] = (unsigned char)(v >> 16);
   cp[3] = (unsigned char)(v >> 24);
   cp += 4;
}

static unsigned char *part_begin(const char *fourcc)
{
   memcpy(cp, fourcc, 4);
   cp += 8;
   return cp;
}

static void part_end(unsigned char *start)
{
   unsigned size = (unsigned)(cp - start);
   start[-4] = (unsigned char)size;
   start[-3] = (unsigned char)(size >> 8);
   start[-2] = (unsigned char)(size >> 16);
   start[-1] = (unsigned char)(size >> 24);
}

/* as validator version 1.0 writes it: no padding, and a name for each
 * element but for system values, which share theirs */
static void signature(const char *fourcc, const sig_element *e, unsigned count, int output)
{
   unsigned char *start = part_begin(fourcc);
   unsigned i, j, names = 8 + count * 32;
   unsigned offsets[8];
   c32(count);
   c32(8);
   for (i = 0; i < count; i++)
   {
      unsigned mask = (1u << e[i].cols) - 1;
      for (j = 0; j < i; j++)
         if (e[i].kind && e[j].kind == e[i].kind && !strcmp(e[j].name, e[i].name))
            break;
      if (j < i)
         offsets[i] = offsets[j];
      else
      {
         offsets[i] = names;
         names += (unsigned)strlen(e[i].name) + 1;
      }
      c32(0);
      c32(offsets[i]);
      c32(e[i].index);
      c32(e[i].sysvalue);
      c32(3);
      c32(i);
      c32(mask | (output ? ((~mask & 0xff) << 8) : 0));
      c32(0);
   }
   for (i = 0; i < count; i++)
   {
      for (j = 0; j < i; j++)
         if (offsets[j] == offsets[i])
            break;
      if (j < i)
         continue;
      strcpy((char *)cp, e[i].name);
      cp += strlen(e[i].name) + 1;
   }
   part_end(start);
}

static unsigned container(unsigned char *out, int pixel, int motion)
{
   static unsigned char bitcode[32768];
   unsigned char *part[5], *start;
   unsigned size = module(bitcode, pixel, motion), i;
   cp = out;
   memcpy(cp, "DXBC", 4);
   cp += 4;
   memset(cp, 0, 16);
   cp += 16;
   c32(1);
   c32(0);
   c32(5);
   cp += 20;
   part[0] = cp;
   start = part_begin("SFI0");
   c32(0);
   c32(0);
   part_end(start);
   part[1] = cp;
   if (pixel)
      signature("ISG1", sig_between, 5, 0);
   else
      signature("ISG1", sig_inputs, sig_input_count, 0);
   part[2] = cp;
   if (pixel)
      signature("OSG1", sig_target, motion ? 3 : 1, 1);
   else
      signature("OSG1", sig_between, 5, 1);
   part[3] = cp;
   /* pipeline state validation, version 0: the stage's own word, the
    * wave lane range, the resources bound */
   start = part_begin("PSV0");
   c32(24);
   c32(pixel ? 0 : 1); /* vertex: writes a position */
   c32(0);
   c32(0);
   c32(0);
   c32(0);
   c32(0xffffffffu);
   c32(pixel ? 3 : 1);
   c32(16);
   c32(2); c32(0); c32(0); c32(0); /* the constants, b0 */
   if (pixel)
   {
      c32(1); c32(0); c32(0); c32(0); /* the sampler, s0 */
      c32(3); c32(0); c32(0); c32(0); /* the texture, t0 */
   }
   part_end(start);
   part[4] = cp;
   start = part_begin("DXIL");
   c32((pixel ? 0u : 1u) << 16 | 0x60);
   c32((size + 24) / 4);
   memcpy(cp, "DXIL", 4);
   cp += 4;
   c32(0x100);
   c32(16);
   c32(size);
   memcpy(cp, bitcode, size);
   cp += size;
   part_end(start);
   for (i = 0; i < 5; i++)
   {
      unsigned at = (unsigned)(part[i] - out);
      out[32 + i * 4] = (unsigned char)at;
      out[33 + i * 4] = (unsigned char)(at >> 8);
      out[34 + i * 4] = (unsigned char)(at >> 16);
      out[35 + i * 4] = (unsigned char)(at >> 24);
   }
   size = (unsigned)(cp - out);
   out[24] = (unsigned char)size;
   out[25] = (unsigned char)(size >> 8);
   out[26] = (unsigned char)(size >> 16);
   out[27] = (unsigned char)(size >> 24);
   /* the digest the runtime takes as the validator's signature */
   dxbc_checksum(out + 20, size - 20, out + 4);
   return size;
}

unsigned dxil_vertex(unsigned char *out)
{
   vertex_kind = VERTEX_BASE;
   memcpy(sig_inputs, sig_vertex, sizeof(sig_vertex));
   sig_input_count = 3;
   return container(out, 0, 0);
}

unsigned dxil_vertex_kind(unsigned char *out, int kind)
{
   static ir_op ops[IR_MAX_OPS];
   const ir_input *inputs;
   unsigned i;
   vertex_ir(kind, ops, &inputs, &sig_input_count);
   vertex_kind = kind;
   memset(sig_inputs, 0, sizeof(sig_inputs));
   for (i = 0; i < sig_input_count; i++)
   {
      sig_inputs[i].name = inputs[i].name;
      sig_inputs[i].index = inputs[i].index;
      sig_inputs[i].cols = inputs[i].columns;
   }
   return container(out, 0, 0);
}

unsigned dxil_pixel(unsigned char *out, int motion) { return container(out, 1, motion); }
