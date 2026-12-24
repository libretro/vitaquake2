/* The Vulkan renderer's two shaders, written out as SPIR-V words. See
 * shadergen.c for what they compute. */
#include "shadergen.h"
#include "vertex_ir.h"

enum
{
   SpvOpExtInstImport = 11, SpvOpMemoryModel = 14, SpvOpEntryPoint = 15, SpvOpExecutionMode = 16,
   SpvOpCapability = 17, SpvOpTypeVoid = 19, SpvOpTypeBool = 20, SpvOpTypeInt = 21, SpvOpTypeFloat = 22,
   SpvOpTypeVector = 23, SpvOpTypeImage = 25, SpvOpTypeSampler = 26, SpvOpTypeSampledImage = 27,
   SpvOpTypeArray = 28, SpvOpTypeStruct = 30, SpvOpTypePointer = 32, SpvOpTypeFunction = 33,
   SpvOpConstant = 43, SpvOpFunction = 54, SpvOpFunctionEnd = 56, SpvOpVariable = 59, SpvOpLoad = 61,
   SpvOpStore = 62, SpvOpAccessChain = 65, SpvOpDecorate = 71, SpvOpMemberDecorate = 72,
   SpvOpCompositeConstruct = 80, SpvOpCompositeExtract = 81, SpvOpSampledImage = 86,
   SpvOpImageSampleImplicitLod = 87, SpvOpFAdd = 129, SpvOpFSub = 131, SpvOpFMul = 133, SpvOpFDiv = 136,
   SpvOpDot = 148, SpvOpFOrdLessThanEqual = 188, SpvOpSelectionMerge = 247, SpvOpLabel = 248,
   SpvOpExtInst = 12, SpvOpConvertFToS = 110, SpvOpIAdd = 128, SpvOpSelect = 169, SpvOpFOrdLessThan = 184,
   SpvOpBranchConditional = 250, SpvOpKill = 252, SpvOpReturn = 253
};
enum { DecBlock = 2, DecArrayStride = 6, DecBuiltIn = 11, DecLocation = 30, DecBinding = 33, DecDescriptorSet = 34, DecOffset = 35 };
enum { ScInput = 1, ScUniform = 2, ScOutput = 3, ScUniformConstant = 0 };

static uint32_t *w;
static unsigned n;
static unsigned next_id;

static unsigned id(void) { return next_id++; }

static void op(unsigned opcode, unsigned count, ...)
{
   va_list ap;
   unsigned i;
   w[n++] = ((count + 1) << 16) | opcode;
   va_start(ap, count);
   for (i = 0; i < count; i++)
      w[n++] = va_arg(ap, unsigned);
   va_end(ap);
}

/* OpEntryPoint and the like: words, then a name, then more words */
static void op_named(unsigned opcode, unsigned pre, const unsigned *prew, const char *name, unsigned post, const unsigned *postw)
{
   unsigned len = (unsigned)strlen(name) / 4 + 1, i;
   unsigned start = n;
   w[n++] = 0;
   for (i = 0; i < pre; i++)
      w[n++] = prew[i];
   memset(&w[n], 0, len * 4);
   for (i = 0; name[i]; i++)
      w[n + i / 4] |= (uint32_t)(unsigned char)name[i] << (8 * (i % 4));
   n += len;
   for (i = 0; i < post; i++)
      w[n++] = postw[i];
   w[start] = ((n - start) << 16) | opcode;
}

static uint32_t fbits(float f)
{
   uint32_t u;
   memcpy(&u, &f, 4);
   return u;
}

enum { GlslFAbs = 4, GlslFloor = 8, GlslFMax = 40 };

typedef struct common_ids
{
   unsigned t_void, t_fn, t_float, t_v2, t_v3, t_v4, t_int, t_uint, t_arr, t_block;
   unsigned p_block, p_uv4, c_int[10], c_nine, cb;
} common_ids;

static void header(void)
{
   n = 0;
   next_id = 1;
   w[n++] = 0x07230203;
   w[n++] = 0x00010000;
   w[n++] = 0;
   w[n++] = 0; /* bound, patched */
   w[n++] = 0;
   op(SpvOpCapability, 1, 1 /* Shader */);
   op(SpvOpMemoryModel, 2, 0 /* Logical */, 1 /* GLSL450 */);
}

static void common_decorate(common_ids *c)
{
   op(SpvOpDecorate, 3, c->t_arr, DecArrayStride, 16);
   op(SpvOpDecorate, 2, c->t_block, DecBlock);
   op(SpvOpMemberDecorate, 4, c->t_block, 0, DecOffset, 0);
   op(SpvOpDecorate, 3, c->cb, DecDescriptorSet, 0);
   op(SpvOpDecorate, 3, c->cb, DecBinding, 0);
}

static void common_types(common_ids *c)
{
   unsigned i;
   op(SpvOpTypeVoid, 1, c->t_void);
   op(SpvOpTypeFunction, 2, c->t_fn, c->t_void);
   op(SpvOpTypeFloat, 2, c->t_float, 32);
   op(SpvOpTypeVector, 3, c->t_v2, c->t_float, 2);
   op(SpvOpTypeVector, 3, c->t_v3, c->t_float, 3);
   op(SpvOpTypeVector, 3, c->t_v4, c->t_float, 4);
   op(SpvOpTypeInt, 3, c->t_int, 32, 1);
   op(SpvOpTypeInt, 3, c->t_uint, 32, 0);
   op(SpvOpConstant, 3, c->t_uint, c->c_nine, 10);
   op(SpvOpTypeArray, 3, c->t_arr, c->t_v4, c->c_nine);
   op(SpvOpTypeStruct, 2, c->t_block, c->t_arr);
   op(SpvOpTypePointer, 3, c->p_block, ScUniform, c->t_block);
   op(SpvOpTypePointer, 3, c->p_uv4, ScUniform, c->t_v4);
   for (i = 0; i < 10; i++)
      op(SpvOpConstant, 3, c->t_int, c->c_int[i], i);
   op(SpvOpVariable, 3, c->p_block, c->cb, ScUniform);
}

static void common_alloc(common_ids *c)
{
   unsigned i;
   c->t_void = id(); c->t_fn = id(); c->t_float = id(); c->t_v2 = id(); c->t_v3 = id(); c->t_v4 = id();
   c->t_int = id(); c->t_uint = id(); c->t_arr = id(); c->t_block = id(); c->p_block = id(); c->p_uv4 = id();
   c->c_nine = id(); c->cb = id();
   for (i = 0; i < 10; i++)
      c->c_int[i] = id();
}

/* the row @i of the constants */
static unsigned row(const common_ids *c, unsigned i)
{
   unsigned p = id(), v = id();
   op(SpvOpAccessChain, 5, c->p_uv4, p, c->cb, c->c_int[0], c->c_int[i]);
   op(SpvOpLoad, 3, c->t_v4, v, p);
   return v;
}

static unsigned binop(unsigned opcode, unsigned type, unsigned a, unsigned b)
{
   unsigned r = id();
   op(opcode, 4, type, r, a, b);
   return r;
}

static unsigned extract(unsigned type, unsigned v, unsigned i)
{
   unsigned r = id();
   op(SpvOpCompositeExtract, 4, type, r, v, i);
   return r;
}

unsigned spirv_vertex(uint32_t *out)
{
   common_ids c;
   unsigned main_fn, t_pv, p_pv, v_pv, p_in3, p_in2, p_in4, p_out4, p_out2, p_out3;
   unsigned in_pos, in_color, in_uv, out_uv, out_color, out_cur, out_prev, c_one;
   unsigned iface[8];
   unsigned pos, p, d[8], clip, ptr, tmp, misc, cur, prev;
   unsigned i;
   w = out;
   header();
   common_alloc(&c);
   main_fn = id(); t_pv = id(); p_pv = id(); v_pv = id();
   p_in3 = id(); p_in2 = id(); p_in4 = id(); p_out4 = id(); p_out2 = id(); p_out3 = id();
   in_pos = id(); in_color = id(); in_uv = id();
   out_uv = id(); out_color = id(); out_cur = id(); out_prev = id(); c_one = id();
   iface[0] = in_pos; iface[1] = in_color; iface[2] = in_uv; iface[3] = v_pv;
   iface[4] = out_uv; iface[5] = out_color; iface[6] = out_cur; iface[7] = out_prev;
   {
      unsigned pre[2];
      pre[0] = 0; /* Vertex */
      pre[1] = main_fn;
      op_named(SpvOpEntryPoint, 2, pre, "main", 8, iface);
   }
   common_decorate(&c);
   op(SpvOpDecorate, 2, t_pv, DecBlock);
   op(SpvOpMemberDecorate, 4, t_pv, 0, DecBuiltIn, 0 /* Position */);
   op(SpvOpDecorate, 3, in_pos, DecLocation, 0);
   op(SpvOpDecorate, 3, in_color, DecLocation, 1);
   op(SpvOpDecorate, 3, in_uv, DecLocation, 2);
   op(SpvOpDecorate, 3, out_uv, DecLocation, 0);
   op(SpvOpDecorate, 3, out_color, DecLocation, 1);
   op(SpvOpDecorate, 3, out_cur, DecLocation, 2);
   op(SpvOpDecorate, 3, out_prev, DecLocation, 3);
   common_types(&c);
   op(SpvOpTypeStruct, 2, t_pv, c.t_v4);
   op(SpvOpTypePointer, 3, p_pv, ScOutput, t_pv);
   op(SpvOpTypePointer, 3, p_in3, ScInput, c.t_v3);
   op(SpvOpTypePointer, 3, p_in2, ScInput, c.t_v2);
   op(SpvOpTypePointer, 3, p_in4, ScInput, c.t_v4);
   op(SpvOpTypePointer, 3, p_out4, ScOutput, c.t_v4);
   op(SpvOpTypePointer, 3, p_out2, ScOutput, c.t_v2);
   op(SpvOpTypePointer, 3, p_out3, ScOutput, c.t_v3);
   op(SpvOpConstant, 3, c.t_float, c_one, fbits(1.0f));
   op(SpvOpVariable, 3, p_pv, v_pv, ScOutput);
   op(SpvOpVariable, 3, p_in3, in_pos, ScInput);
   op(SpvOpVariable, 3, p_in4, in_color, ScInput);
   op(SpvOpVariable, 3, p_in2, in_uv, ScInput);
   op(SpvOpVariable, 3, p_out2, out_uv, ScOutput);
   op(SpvOpVariable, 3, p_out4, out_color, ScOutput);
   op(SpvOpVariable, 3, p_out3, out_cur, ScOutput);
   op(SpvOpVariable, 3, p_out3, out_prev, ScOutput);

   op(SpvOpFunction, 4, c.t_void, main_fn, 0, c.t_fn);
   op(SpvOpLabel, 1, id());
   pos = id();
   op(SpvOpLoad, 3, c.t_v3, pos, in_pos);
   p = id();
   op(SpvOpCompositeConstruct, 4, c.t_v4, p, pos, c_one);
   for (i = 0; i < 8; i++)
   {
      unsigned r;
      d[i] = 0;
      if (i == 6)
         continue;
      r = row(&c, i);
      d[i] = binop(SpvOpDot, c.t_float, r, p);
   }
   clip = id();
   op(SpvOpCompositeConstruct, 6, c.t_v4, clip, d[0], d[1], d[2], d[3]);
   ptr = id();
   op(SpvOpAccessChain, 4, p_out4, ptr, v_pv, c.c_int[0]);
   op(SpvOpStore, 2, ptr, clip);
   tmp = id();
   op(SpvOpLoad, 3, c.t_v2, tmp, in_uv);
   op(SpvOpStore, 2, out_uv, tmp);
   tmp = id();
   op(SpvOpLoad, 3, c.t_v4, tmp, in_color);
   op(SpvOpStore, 2, out_color, tmp);
   /* where it is, less the jitter */
   misc = row(&c, 8);
   cur = id();
   {
      /* (one step a statement: the order the words come in is the same
       * whatever compiler builds this) */
      unsigned mx = extract(c.t_float, misc, 0);
      unsigned my = extract(c.t_float, misc, 1);
      unsigned jx = binop(SpvOpFMul, c.t_float, mx, d[3]);
      unsigned jy = binop(SpvOpFMul, c.t_float, my, d[3]);
      unsigned cx = binop(SpvOpFSub, c.t_float, d[0], jx);
      unsigned cy = binop(SpvOpFSub, c.t_float, d[1], jy);
      op(SpvOpCompositeConstruct, 5, c.t_v3, cur, cx, cy, d[3]);
   }
   op(SpvOpStore, 2, out_cur, cur);
   prev = id();
   op(SpvOpCompositeConstruct, 5, c.t_v3, prev, d[4], d[5], d[7]);
   op(SpvOpStore, 2, out_prev, prev);
   op(SpvOpReturn, 0);
   op(SpvOpFunctionEnd, 0);
   w[3] = next_id;
   return n;
}

unsigned spirv_fragment(uint32_t *out, int motion)
{
   common_ids c;
   unsigned main_fn, p_in2, p_in3, p_in4, p_out4, t_bool, t_image, t_sampler, t_simage, p_image, p_sampler;
   unsigned in_uv, in_color, in_cur, in_prev, o0, o1, tex, samp, c_zero;
   unsigned iface[6];
   unsigned misc, si, a, b, t, col, cond, l_kill, l_go, cur, prev, mv;
   w = out;
   header();
   common_alloc(&c);
   main_fn = id(); p_in2 = id(); p_in3 = id(); p_in4 = id(); p_out4 = id(); t_bool = id();
   t_image = id(); t_sampler = id(); t_simage = id(); p_image = id(); p_sampler = id();
   in_uv = id(); in_color = id(); in_cur = id(); in_prev = id(); o0 = id(); o1 = id();
   tex = id(); samp = id(); c_zero = id();
   iface[0] = in_uv; iface[1] = in_color; iface[2] = in_cur; iface[3] = in_prev; iface[4] = o0; iface[5] = o1;
   {
      unsigned pre[2];
      pre[0] = 4; /* Fragment */
      pre[1] = main_fn;
      /* (the plain shader has the same ids and leaves three unused) */
      if (motion)
         op_named(SpvOpEntryPoint, 2, pre, "main", 6, iface);
      else
      {
         iface[2] = o0;
         op_named(SpvOpEntryPoint, 2, pre, "main", 3, iface);
      }
   }
   op(SpvOpExecutionMode, 2, main_fn, 7 /* OriginUpperLeft */);
   common_decorate(&c);
   op(SpvOpDecorate, 3, in_uv, DecLocation, 0);
   op(SpvOpDecorate, 3, in_color, DecLocation, 1);
   if (motion)
   {
      op(SpvOpDecorate, 3, in_cur, DecLocation, 2);
      op(SpvOpDecorate, 3, in_prev, DecLocation, 3);
      op(SpvOpDecorate, 3, o1, DecLocation, 1);
   }
   op(SpvOpDecorate, 3, o0, DecLocation, 0);
   op(SpvOpDecorate, 3, tex, DecDescriptorSet, 1);
   op(SpvOpDecorate, 3, tex, DecBinding, 0);
   op(SpvOpDecorate, 3, samp, DecDescriptorSet, 2);
   op(SpvOpDecorate, 3, samp, DecBinding, 0);
   common_types(&c);
   op(SpvOpTypeBool, 1, t_bool);
   op(SpvOpTypeImage, 8, t_image, c.t_float, 1 /* 2D */, 0, 0, 0, 1 /* sampled */, 0);
   op(SpvOpTypeSampler, 1, t_sampler);
   op(SpvOpTypeSampledImage, 2, t_simage, t_image);
   op(SpvOpTypePointer, 3, p_image, ScUniformConstant, t_image);
   op(SpvOpTypePointer, 3, p_sampler, ScUniformConstant, t_sampler);
   op(SpvOpTypePointer, 3, p_in2, ScInput, c.t_v2);
   op(SpvOpTypePointer, 3, p_in3, ScInput, c.t_v3);
   op(SpvOpTypePointer, 3, p_in4, ScInput, c.t_v4);
   op(SpvOpTypePointer, 3, p_out4, ScOutput, c.t_v4);
   op(SpvOpConstant, 3, c.t_float, c_zero, fbits(0.0f));
   op(SpvOpVariable, 3, p_in2, in_uv, ScInput);
   op(SpvOpVariable, 3, p_in4, in_color, ScInput);
   if (motion)
   {
      op(SpvOpVariable, 3, p_in3, in_cur, ScInput);
      op(SpvOpVariable, 3, p_in3, in_prev, ScInput);
      op(SpvOpVariable, 3, p_out4, o1, ScOutput);
   }
   op(SpvOpVariable, 3, p_out4, o0, ScOutput);
   op(SpvOpVariable, 3, p_image, tex, ScUniformConstant);
   op(SpvOpVariable, 3, p_sampler, samp, ScUniformConstant);

   op(SpvOpFunction, 4, c.t_void, main_fn, 0, c.t_fn);
   op(SpvOpLabel, 1, id());
   misc = row(&c, 8);
   a = id();
   op(SpvOpLoad, 3, t_image, a, tex);
   b = id();
   op(SpvOpLoad, 3, t_sampler, b, samp);
   si = id();
   op(SpvOpSampledImage, 4, t_simage, si, a, b);
   a = id();
   op(SpvOpLoad, 3, c.t_v2, a, in_uv);
   b = extract(c.t_float, misc, 3);
   t = id();
   op(SpvOpImageSampleImplicitLod, 6, c.t_v4, t, si, a, 1 /* Bias */, b);
   a = id();
   op(SpvOpLoad, 3, c.t_v4, a, in_color);
   col = binop(SpvOpFMul, c.t_v4, t, a);
   a = extract(c.t_float, col, 3);
   b = extract(c.t_float, misc, 2);
   cond = binop(SpvOpFOrdLessThanEqual, t_bool, a, b);
   l_kill = id();
   l_go = id();
   op(SpvOpSelectionMerge, 2, l_go, 0);
   op(SpvOpBranchConditional, 3, cond, l_kill, l_go);
   op(SpvOpLabel, 1, l_kill);
   op(SpvOpKill, 0);
   op(SpvOpLabel, 1, l_go);
   op(SpvOpStore, 2, o0, col);
   if (motion)
   {
      cur = id();
      op(SpvOpLoad, 3, c.t_v3, cur, in_cur);
      prev = id();
      op(SpvOpLoad, 3, c.t_v3, prev, in_prev);
      {
         unsigned cw = extract(c.t_float, cur, 2);
         unsigned pw = extract(c.t_float, prev, 2);
         unsigned cx = extract(c.t_float, cur, 0);
         unsigned cy = extract(c.t_float, cur, 1);
         unsigned px = extract(c.t_float, prev, 0);
         unsigned py = extract(c.t_float, prev, 1);
         unsigned cxn = binop(SpvOpFDiv, c.t_float, cx, cw);
         unsigned cyn = binop(SpvOpFDiv, c.t_float, cy, cw);
         unsigned pxn = binop(SpvOpFDiv, c.t_float, px, pw);
         unsigned pyn = binop(SpvOpFDiv, c.t_float, py, pw);
         unsigned mx = binop(SpvOpFSub, c.t_float, pxn, cxn);
         unsigned my = binop(SpvOpFSub, c.t_float, pyn, cyn);
         /* scaled and offset by the batch, so that what is blended
          * leaves the motion behind it as it is */
         unsigned how = row(&c, 9);
         unsigned scale = extract(c.t_float, how, 0);
         unsigned bias = extract(c.t_float, how, 1);
         unsigned alpha = extract(c.t_float, how, 2);
         mx = binop(SpvOpFMul, c.t_float, mx, scale);
         my = binop(SpvOpFMul, c.t_float, my, scale);
         mx = binop(SpvOpFAdd, c.t_float, mx, bias);
         my = binop(SpvOpFAdd, c.t_float, my, bias);
         mv = id();
         op(SpvOpCompositeConstruct, 6, c.t_v4, mv, mx, my, bias, alpha);
      }
      op(SpvOpStore, 2, o1, mv);
   }
   op(SpvOpReturn, 0);
   op(SpvOpFunctionEnd, 0);
   w[3] = next_id;
   return n;
}

static unsigned glsl(unsigned set, unsigned type, unsigned what, unsigned args, unsigned a, unsigned b)
{
   unsigned r = id();
   if (args == 1)
      op(SpvOpExtInst, 5, type, r, set, what, a);
   else
      op(SpvOpExtInst, 6, type, r, set, what, a, b);
   return r;
}

/* A shader of vertex_ir.c's */
unsigned spirv_vertex_kind(uint32_t *out, int kind)
{
   static ir_op ops[IR_MAX_OPS];
   static unsigned v[IR_MAX_OPS];
   static const unsigned columns[5] = { 4, 2, 4, 3, 3 };
   const ir_input *inputs;
   unsigned input_count, count = vertex_ir(kind, ops, &inputs, &input_count);
   unsigned t_void, t_fn, t_float, t_vec[5], t_int, t_uint, t_bool, t_arr, t_block, t_pv;
   unsigned p_block, p_float, p_pv, p_in[5], p_out[5], c_rows, c_ints[96], c_floats[32], cb, set, main_fn;
   unsigned v_in[5], v_out[5], loaded[5], iface[10], parts[5][4];
   float floats[32];
   unsigned float_count = 0, i, k, n_iface = 0;
   uint32_t pre[2];

   w = out;
   n = 0;
   next_id = 1;
   w[n++] = 0x07230203;
   w[n++] = 0x00010000;
   w[n++] = 0;
   w[n++] = 0;
   w[n++] = 0;
   t_void = id(); t_fn = id(); t_float = id(); t_int = id(); t_uint = id(); t_bool = id();
   for (i = 2; i < 5; i++)
      t_vec[i] = id();
   t_arr = id(); t_block = id(); t_pv = id(); p_block = id(); p_float = id(); p_pv = id();
   for (i = 2; i < 5; i++)
   {
      p_in[i] = id();
      p_out[i] = id();
   }
   c_rows = id(); cb = id(); set = id(); main_fn = id();
   for (i = 0; i < vertex_rows[kind]; i++)
      c_ints[i] = id();
   for (i = 0; i < count; i++)
      if (ops[i].op == IR_NUMBER)
      {
         floats[float_count] = ops[i].f;
         v[i] = c_floats[float_count++] = id();
      }
   floats[float_count] = 1.0f;
   c_floats[float_count] = id();
   floats[float_count + 1] = 0.0f;
   c_floats[float_count + 1] = id();
   for (i = 0; i < input_count; i++)
      iface[n_iface++] = v_in[i] = id();
   for (i = 0; i < 5; i++)
      iface[n_iface++] = v_out[i] = id();

   op(SpvOpCapability, 1, 1 /* Shader */);
   pre[0] = set;
   op_named(SpvOpExtInstImport, 1, pre, "GLSL.std.450", 0, NULL);
   op(SpvOpMemoryModel, 2, 0, 1);
   pre[0] = 0; /* Vertex */
   pre[1] = main_fn;
   op_named(SpvOpEntryPoint, 2, pre, "main", n_iface, iface);
   op(SpvOpDecorate, 3, t_arr, DecArrayStride, 16);
   op(SpvOpDecorate, 2, t_block, DecBlock);
   op(SpvOpMemberDecorate, 4, t_block, 0, DecOffset, 0);
   op(SpvOpDecorate, 3, cb, DecDescriptorSet, 0);
   op(SpvOpDecorate, 3, cb, DecBinding, 0);
   op(SpvOpDecorate, 2, t_pv, DecBlock);
   op(SpvOpMemberDecorate, 4, t_pv, 0, DecBuiltIn, 0 /* Position */);
   for (i = 0; i < input_count; i++)
      op(SpvOpDecorate, 3, v_in[i], DecLocation, i);
   for (i = 1; i < 5; i++)
      op(SpvOpDecorate, 3, v_out[i], DecLocation, i - 1);

   op(SpvOpTypeVoid, 1, t_void);
   op(SpvOpTypeFunction, 2, t_fn, t_void);
   op(SpvOpTypeFloat, 2, t_float, 32);
   op(SpvOpTypeInt, 3, t_int, 32, 1);
   op(SpvOpTypeInt, 3, t_uint, 32, 0);
   op(SpvOpTypeBool, 1, t_bool);
   for (i = 2; i < 5; i++)
      op(SpvOpTypeVector, 3, t_vec[i], t_float, i);
   op(SpvOpConstant, 3, t_uint, c_rows, vertex_rows[kind]);
   op(SpvOpTypeArray, 3, t_arr, t_vec[4], c_rows);
   op(SpvOpTypeStruct, 2, t_block, t_arr);
   op(SpvOpTypeStruct, 2, t_pv, t_vec[4]);
   op(SpvOpTypePointer, 3, p_block, ScUniform, t_block);
   op(SpvOpTypePointer, 3, p_float, ScUniform, t_vec[4]);
   op(SpvOpTypePointer, 3, p_pv, ScOutput, t_pv);
   for (i = 2; i < 5; i++)
   {
      op(SpvOpTypePointer, 3, p_in[i], ScInput, t_vec[i]);
      op(SpvOpTypePointer, 3, p_out[i], ScOutput, t_vec[i]);
   }
   for (i = 0; i < vertex_rows[kind]; i++)
      op(SpvOpConstant, 3, t_int, c_ints[i], i);
   for (i = 0; i <= float_count + 1; i++)
      op(SpvOpConstant, 3, t_float, c_floats[i], fbits(floats[i]));
   op(SpvOpVariable, 3, p_block, cb, ScUniform);
   for (i = 0; i < input_count; i++)
      op(SpvOpVariable, 3, p_in[inputs[i].columns], v_in[i], ScInput);
   op(SpvOpVariable, 3, p_pv, v_out[0], ScOutput);
   for (i = 1; i < 5; i++)
      op(SpvOpVariable, 3, p_out[columns[i]], v_out[i], ScOutput);

   op(SpvOpFunction, 4, t_void, main_fn, 0, t_fn);
   op(SpvOpLabel, 1, id());
   for (i = 0; i < input_count; i++)
   {
      loaded[i] = id();
      op(SpvOpLoad, 3, t_vec[inputs[i].columns], loaded[i], v_in[i]);
   }
   for (i = 0; i < count; i++)
   {
      const ir_op *o = &ops[i];
      unsigned p, r, q;
      switch (o->op)
      {
         case IR_INPUT:
            v[i] = extract(t_float, loaded[o->a], o->b);
            break;
         case IR_CONST:
         case IR_TABLE:
            if (o->op == IR_CONST)
               q = c_ints[o->a];
            else
            {
               r = id();
               op(SpvOpConvertFToS, 3, t_int, r, v[o->a]);
               q = binop(SpvOpIAdd, t_int, r, c_ints[TABLE_ROW]);
            }
            p = id();
            op(SpvOpAccessChain, 5, p_float, p, cb, c_ints[0], q);
            r = id();
            op(SpvOpLoad, 3, t_vec[4], r, p);
            v[i] = extract(t_float, r, o->b);
            break;
         case IR_ADD:   v[i] = binop(SpvOpFAdd, t_float, v[o->a], v[o->b]); break;
         case IR_SUB:   v[i] = binop(SpvOpFSub, t_float, v[o->a], v[o->b]); break;
         case IR_MUL:   v[i] = binop(SpvOpFMul, t_float, v[o->a], v[o->b]); break;
         case IR_MAX:   v[i] = glsl(set, t_float, GlslFMax, 2, v[o->a], v[o->b]); break;
         case IR_FLOOR: v[i] = glsl(set, t_float, GlslFloor, 1, v[o->a], 0); break;
         case IR_ABS:   v[i] = glsl(set, t_float, GlslFAbs, 1, v[o->a], 0); break;
         case IR_LESS:
            p = id();
            op(SpvOpFOrdLessThan, 4, t_bool, p, v[o->a], c_floats[float_count + 1]);
            v[i] = id();
            op(SpvOpSelect, 5, t_float, v[i], p, v[o->b], v[o->c]);
            break;
         case IR_ROW:
            p = id();
            op(SpvOpCompositeConstruct, 6, t_vec[4], p, v[o->a], v[o->b], v[o->c], c_floats[float_count]);
            q = id();
            op(SpvOpAccessChain, 5, p_float, q, cb, c_ints[0], c_ints[o->d]);
            r = id();
            op(SpvOpLoad, 3, t_vec[4], r, q);
            v[i] = binop(SpvOpDot, t_float, r, p);
            break;
         case IR_OUTPUT:
            parts[o->a][o->b] = v[o->c];
            break;
         default:
            break;
      }
   }
   for (i = 0; i < 5; i++)
   {
      unsigned whole = id(), at = v_out[i];
      w[n++] = ((3 + columns[i]) << 16) | SpvOpCompositeConstruct;
      w[n++] = t_vec[columns[i]];
      w[n++] = whole;
      for (k = 0; k < columns[i]; k++)
         w[n++] = parts[i][k];
      if (!i)
      {
         at = id();
         op(SpvOpAccessChain, 4, p_out[4], at, v_out[0], c_ints[0]);
      }
      op(SpvOpStore, 2, at, whole);
   }
   op(SpvOpReturn, 0);
   op(SpvOpFunctionEnd, 0);
   w[3] = next_id;
   return n;
}
