/* The Metal renderer's shaders as AIR, the Apple Intermediate
 * Representation: an LLVM bitcode module of the age Metal 1.1 was (LLVM
 * 3.5: metadata with types, operands by distance) with Apple's metadata
 * saying what each argument and result is, in the .metallib container
 * newLibraryWithData: takes. It is the AIR of macOS 10.11, iOS 9 and tvOS
 * 9; a system takes the AIR of every one before it. There is no Metal
 * shading language anywhere. See shadergen.c for what the shaders compute.
 *
 * The forms are the ones Apple's own compiler writes for that target and
 * no others: fast floating point on single numbers and on vectors,
 * comparisons that are olt or ogt, select, conversions to and from i32,
 * rows loaded whole from the constants, air.sample_texture_2d.v4f32 and
 * air.discard_fragment. A row of four is a dot written out, a whole part
 * is a conversion there and back and a step down, so that no function of
 * Metal's beside those two is called.
 *
 * Where a shader's arguments go (ref_gl/rhi/rhi_metal.c): a vertex
 * function's attributes are numbered as its inputs are, the constants are
 * buffer AIR_VERTEX_BUFFER of a vertex function and buffer 0 of the
 * fragment function, which has texture 0 and sampler 0. */
#include "shadergen.h"
#include "vertex_ir.h"

/* (after the vertex streams, of which a model has five) */
#define AIR_VERTEX_BUFFER 5

/* --- the bitstream --- */

static unsigned char *bs;
static unsigned long bs_bits;
#define ABBREV_WIDTH 3

static void bits(unsigned long v, unsigned n)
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
      bits((v & (hi - 1)) | hi, n);
      v >>= n - 1;
   }
   bits(v, n);
}

static void align32(void)
{
   while (bs_bits & 31)
      bits(0, 1);
}

/* (@outer: how wide the abbreviation numbers are where the block is: 2
 * outside every block) */
static unsigned long block_enter_in(unsigned id, unsigned outer)
{
   unsigned long at;
   bits(1, outer);
   vbr(id, 8);
   vbr(ABBREV_WIDTH, 4);
   align32();
   at = bs_bits >> 3;
   bits(0, 32);
   return at;
}

static unsigned long block_enter(unsigned id) { return block_enter_in(id, ABBREV_WIDTH); }

static void put32(unsigned char *at, unsigned long v)
{
   at[0] = (unsigned char)v;
   at[1] = (unsigned char)(v >> 8);
   at[2] = (unsigned char)(v >> 16);
   at[3] = (unsigned char)(v >> 24);
}

static void block_exit(unsigned long at)
{
   bits(0, ABBREV_WIDTH);
   align32();
   put32(bs + at, ((bs_bits >> 3) - at - 4) / 4);
}

#define MAX_OPS 640
static unsigned long rec_ops[MAX_OPS];
static unsigned rec_count;

static void rec_begin(void) { rec_count = 0; }

static void rec_op(unsigned long v)
{
   if (rec_count == MAX_OPS)
   {
      fprintf(stderr, "shadergen: an AIR record of too many operands\n");
      exit(1);
   }
   rec_ops[rec_count++] = v;
}

static void rec_text(const char *s)
{
   for (; *s; s++)
      rec_op((unsigned char)*s);
}

static void rec_end(unsigned code)
{
   unsigned i;
   bits(3, ABBREV_WIDTH);
   vbr(code, 6);
   vbr(rec_count, 6);
   for (i = 0; i < rec_count; i++)
      vbr(rec_ops[i], 6);
}

static void rec(unsigned code, unsigned count, ...)
{
   va_list ap;
   unsigned i;
   rec_begin();
   va_start(ap, count);
   for (i = 0; i < count; i++)
      rec_op(va_arg(ap, unsigned long));
   va_end(ap);
   rec_end(code);
}

#define UL(x) ((unsigned long)(x))

/* --- what a module is made of --- */

enum { BLOCK_MODULE = 8, BLOCK_PARAMATTR = 9, BLOCK_PARAMATTR_GROUP = 10, BLOCK_CONSTANTS = 11, BLOCK_FUNCTION = 12,
   BLOCK_VALUE_SYMTAB = 14, BLOCK_METADATA = 15, BLOCK_TYPE = 17 };
enum { TYPE_VOID = 2, TYPE_FLOAT = 3, TYPE_LABEL = 5, TYPE_OPAQUE = 6, TYPE_INTEGER = 7, TYPE_POINTER = 8, TYPE_ARRAY = 11,
   TYPE_VECTOR = 12, TYPE_METADATA = 16, TYPE_STRUCT_ANON = 18, TYPE_STRUCT_NAME = 19, TYPE_STRUCT_NAMED = 20,
   TYPE_FUNCTION = 21 };
enum { CST_SETTYPE = 1, CST_NULL = 2, CST_UNDEF = 3, CST_INTEGER = 4, CST_FLOAT = 6, CST_DATA = 22 };
enum { INST_BINOP = 2, INST_CAST = 3, INST_EXTRACTELT = 6, INST_INSERTELT = 7, INST_RET = 10, INST_BR = 11, INST_LOAD = 20,
   INST_INSERTVAL = 27, INST_CMP2 = 28, INST_VSELECT = 29, INST_INBOUNDS_GEP = 30, INST_CALL = 34 };
enum { BIN_ADD = 0, BIN_SUB = 1, BIN_MUL = 2 };
enum { CAST_SEXT = 2, CAST_FPTOSI = 4, CAST_SITOFP = 6 };
enum { FCMP_OGT = 2, FCMP_OLT = 4 };
/* (no NaNs, no infinities, no signed zeros, reciprocals, any order) */
#define FAST_MATH 31
enum { ATTR_NOCAPTURE = 11, ATTR_NODUPLICATE = 12, ATTR_NOUNWIND = 18, ATTR_READNONE = 20, ATTR_READONLY = 21 };

typedef struct air_type
{
   const char *name;
   unsigned code, count;
   unsigned long ops[10];
} air_type;

typedef struct air_const
{
   unsigned type, code, count;
   unsigned long ops[4];
} air_const;

/* A value an instruction takes: which list it is in, and its place there.
 * Its number in the module is known when all the lists are full. */
#define REF_FUNCTION 0x10000000ul
#define REF_MODULE   0x20000000ul /* a constant metadata names */
#define REF_ARG      0x30000000ul
#define REF_CONST    0x40000000ul
#define REF_INST     0x50000000ul
#define REF_LIST     0xf0000000ul

typedef struct air_inst
{
   unsigned code, count, refs; /* refs: a bit an operand that is a value */
   int value;                  /* whether it makes one */
   unsigned long ops[10];
} air_inst;

typedef struct air_function
{
   const char *name;
   unsigned type, attrs;
} air_function;

/* metadata: a string, or a node of pairs (type, value) */
typedef struct air_md
{
   const char *text;
   unsigned count;
   unsigned long ops[48];
} air_md;

typedef struct air_named
{
   const char *name;
   unsigned count;
   unsigned long nodes[3];
} air_named;

/* an attribute group: who it is for (a parameter from 1, ~0 the function) */
typedef struct air_group
{
   unsigned long who;
   unsigned attrs[3], count;
   int strings;
} air_group;

static air_type types[48];
static unsigned type_count;
static air_const module_consts[32], consts[128];
static unsigned module_const_count, const_count;
static air_inst insts[1536];
static unsigned inst_count, value_count, block_count;
static air_function functions[3];
static unsigned function_count, arg_count;
static air_md mds[96];
static unsigned md_count;
static air_named named[8];
static unsigned named_count;
static air_group groups[8];
static unsigned group_count;
/* attribute lists: the groups of each, from 1 */
static unsigned lists[4][4], list_counts[4], list_count;
static char texts[4096];
static unsigned text_used;

static unsigned t_void, t_float, t_i1, t_i32, t_i64, t_md, t_v2, t_v3, t_v4, t_v2i, t_rows, t_block, t_block_p, t_v4_p,
   t_sdk, t_texture_p, t_sampler_p, t_entry_p, t_sample_p, t_discard_p, t_result;

static void overflow(const char *what)
{
   fprintf(stderr, "shadergen: an AIR module of too many %s\n", what);
   exit(1);
}

static unsigned type_add(const char *name, unsigned code, unsigned count, ...)
{
   air_type *t = &types[type_count];
   va_list ap;
   unsigned i;
   if (type_count == sizeof(types) / sizeof(types[0]))
      overflow("types");
   t->name = name;
   t->code = code;
   t->count = count;
   va_start(ap, count);
   for (i = 0; i < count; i++)
      t->ops[i] = va_arg(ap, unsigned long);
   va_end(ap);
   return type_count++;
}

static unsigned const_in(air_const *pool, unsigned *count, unsigned room, unsigned type, unsigned code, unsigned n,
      const unsigned long *ops)
{
   unsigned i;
   air_const c;
   memset(&c, 0, sizeof(c));
   c.type = type;
   c.code = code;
   c.count = n;
   for (i = 0; i < n; i++)
      c.ops[i] = ops[i];
   for (i = 0; i < *count; i++)
      if (!memcmp(&pool[i], &c, sizeof(c)))
         return i;
   if (*count == room)
      overflow("constants");
   memcpy(&pool[*count], &c, sizeof(c));
   return (*count)++;
}

static unsigned long const_make(unsigned type, unsigned code, unsigned n, const unsigned long *ops)
{
   return REF_CONST | const_in(consts, &const_count, sizeof(consts) / sizeof(consts[0]), type, code, n, ops);
}

/* (a whole number that is nought is written as the null of its type) */
static unsigned long const_int(unsigned type, unsigned long v)
{
   unsigned long op = v << 1;
   return v ? const_make(type, CST_INTEGER, 1, &op) : const_make(type, CST_NULL, 0, NULL);
}

static unsigned long const_float(float f)
{
   uint32_t u;
   unsigned long op;
   memcpy(&u, &f, 4);
   op = u;
   return const_make(t_float, CST_FLOAT, 1, &op);
}

static unsigned long module_i32(unsigned long v)
{
   unsigned long op = v << 1;
   return REF_MODULE | const_in(module_consts, &module_const_count, sizeof(module_consts) / sizeof(module_consts[0]), t_i32,
         v ? CST_INTEGER : CST_NULL, v ? 1 : 0, &op);
}

static unsigned long inst(unsigned code, int value, unsigned refs, unsigned count, ...)
{
   air_inst *in = &insts[inst_count];
   va_list ap;
   unsigned i;
   if (inst_count == sizeof(insts) / sizeof(insts[0]))
      overflow("instructions");
   in->code = code;
   in->count = count;
   in->refs = refs;
   in->value = value;
   va_start(ap, count);
   for (i = 0; i < count; i++)
      in->ops[i] = va_arg(ap, unsigned long);
   va_end(ap);
   inst_count++;
   return value ? REF_INST | value_count++ : 0;
}

static unsigned long binop(unsigned op, unsigned long a, unsigned long b)
{
   return inst(INST_BINOP, 1, 3, 4, a, b, UL(op), UL(FAST_MATH));
}

static unsigned long compare(unsigned test, unsigned long a, unsigned long b)
{
   return inst(INST_CMP2, 1, 3, 3, a, b, UL(test));
}

static unsigned long choose(unsigned long test, unsigned long yes, unsigned long no)
{
   return inst(INST_VSELECT, 1, 7, 3, yes, no, test);
}

static unsigned long convert(unsigned op, unsigned long v, unsigned to)
{
   return inst(INST_CAST, 1, 1, 3, v, UL(to), UL(op));
}

static unsigned long part(unsigned long vector, unsigned i)
{
   unsigned long which = const_int(t_i32, i);
   return inst(INST_EXTRACTELT, 1, 3, 2, vector, which);
}

/* @count numbers as a vector of @type */
static unsigned long vector(unsigned type, const unsigned long *parts, unsigned count)
{
   unsigned long v = const_make(type, CST_UNDEF, 0, NULL);
   unsigned i;
   for (i = 0; i < count; i++)
   {
      unsigned long which = const_int(t_i32, i);
      v = inst(INST_INSERTELT, 1, 7, 3, v, parts[i], which);
   }
   return v;
}

/* a row of the constants, from the buffer that is argument @buffer */
static unsigned long row_at(unsigned buffer, unsigned long index)
{
   /* (one step a statement: the order things are made in is the same
    * whatever compiler builds this) */
   unsigned long first = const_int(t_i64, 0);
   unsigned long member = const_int(t_i32, 0);
   unsigned long p = inst(INST_INBOUNDS_GEP, 1, 15, 4, REF_ARG | buffer, first, member, index);
   /* (aligned to 16: a batch's constants start on 256) */
   return inst(INST_LOAD, 1, 1, 3, p, UL(5), UL(0));
}

/* --- metadata --- */

static const char *text_keep(const char *s)
{
   char *at = texts + text_used;
   if (text_used + strlen(s) + 1 > sizeof(texts))
      overflow("names");
   strcpy(at, s);
   text_used += (unsigned)strlen(s) + 1;
   return at;
}

static unsigned md_new(void)
{
   if (md_count == sizeof(mds) / sizeof(mds[0]))
      overflow("metadata");
   memset(&mds[md_count], 0, sizeof(mds[0]));
   return md_count++;
}

static unsigned md_string(const char *s)
{
   unsigned i;
   for (i = 0; i < md_count; i++)
      if (mds[i].text && !strcmp(mds[i].text, s))
         return i;
   i = md_new();
   mds[i].text = text_keep(s);
   return i;
}

/* A node: its format has a letter an operand - s a string, i a 32-bit
 * number, n a node, f the entry function */
static unsigned md_node(const char *format, ...)
{
   unsigned at = md_new(), n = 0;
   va_list ap;
   va_start(ap, format);
   for (; *format; format++)
   {
      unsigned long type = t_md, value;
      if (n + 2 > sizeof(mds[0].ops) / sizeof(mds[0].ops[0]))
         overflow("metadata operands");
      if (*format == 's')
         value = md_string(va_arg(ap, const char *));
      else if (*format == 'n')
         value = va_arg(ap, unsigned);
      else if (*format == 'i')
      {
         type = t_i32;
         value = module_i32(va_arg(ap, unsigned));
      }
      else
      {
         type = t_entry_p;
         value = REF_FUNCTION;
      }
      mds[at].ops[n++] = type;
      mds[at].ops[n++] = value;
   }
   va_end(ap);
   mds[at].count = n;
   return at;
}

/* a node of nodes */
static unsigned md_list(const unsigned *nodes, unsigned count)
{
   unsigned at = md_new(), i;
   for (i = 0; i < count; i++)
   {
      mds[at].ops[i * 2] = t_md;
      mds[at].ops[i * 2 + 1] = nodes[i];
   }
   mds[at].count = count * 2;
   return at;
}

static void md_name(const char *name, unsigned count, unsigned a, unsigned b, unsigned c)
{
   air_named *n = &named[named_count++];
   n->name = name;
   n->count = count;
   n->nodes[0] = a;
   n->nodes[1] = b;
   n->nodes[2] = c;
}

/* --- the module --- */

static unsigned group_add(unsigned long who, int strings, unsigned count, unsigned a, unsigned b, unsigned c)
{
   air_group *g = &groups[group_count];
   g->who = who;
   g->strings = strings;
   g->count = count;
   g->attrs[0] = a;
   g->attrs[1] = b;
   g->attrs[2] = c;
   return ++group_count;
}

static void module_says(int ios);

static void module_begin(int fragment, int ios, unsigned rows)
{
   type_count = module_const_count = const_count = inst_count = value_count = function_count = md_count = 0;
   named_count = group_count = list_count = text_used = arg_count = 0;
   block_count = 1;
   memset(module_consts, 0, sizeof(module_consts));
   memset(consts, 0, sizeof(consts));
   memset(list_counts, 0, sizeof(list_counts));
   t_float = type_add(NULL, TYPE_FLOAT, 0);
   t_v4 = type_add(NULL, TYPE_VECTOR, 2, UL(4), UL(t_float));
   t_v2 = type_add(NULL, TYPE_VECTOR, 2, UL(2), UL(t_float));
   t_v3 = type_add(NULL, TYPE_VECTOR, 2, UL(3), UL(t_float));
   t_rows = type_add(NULL, TYPE_ARRAY, 2, UL(rows), UL(t_v4));
   t_block = type_add("q2_constants", TYPE_STRUCT_NAMED, 2, UL(0), UL(t_rows));
   t_block_p = type_add(NULL, TYPE_POINTER, 2, UL(t_block), UL(1));
   t_v4_p = type_add(NULL, TYPE_POINTER, 2, UL(t_v4), UL(1));
   t_i1 = type_add(NULL, TYPE_INTEGER, 1, UL(1));
   t_i32 = type_add(NULL, TYPE_INTEGER, 1, UL(32));
   t_i64 = type_add(NULL, TYPE_INTEGER, 1, UL(64));
   t_void = type_add(NULL, TYPE_VOID, 0);
   t_md = type_add(NULL, TYPE_METADATA, 0);
   t_sdk = type_add(NULL, TYPE_ARRAY, 2, UL(2), UL(t_i32));
   if (fragment)
   {
      unsigned t, fn;
      type_add(NULL, TYPE_LABEL, 0);
      t_v2i = type_add(NULL, TYPE_VECTOR, 2, UL(2), UL(t_i32));
      t = type_add("struct._texture_2d_t", TYPE_OPAQUE, 1, UL(0));
      t_texture_p = type_add(NULL, TYPE_POINTER, 2, UL(t), UL(1));
      t = type_add("struct._sampler_t", TYPE_OPAQUE, 1, UL(0));
      t_sampler_p = type_add(NULL, TYPE_POINTER, 2, UL(t), UL(2));
      fn = type_add(NULL, TYPE_FUNCTION, 7, UL(0), UL(t_v4), UL(t_v2), UL(t_v4), UL(t_block_p), UL(t_texture_p),
            UL(t_sampler_p));
      t_entry_p = type_add(NULL, TYPE_POINTER, 2, UL(fn), UL(0));
      /* texture, sampler, where, whether an offset follows, the offset,
       * whether the last is a level and not a bias, the level or bias */
      fn = type_add(NULL, TYPE_FUNCTION, 9, UL(0), UL(t_v4), UL(t_texture_p), UL(t_sampler_p), UL(t_v2), UL(t_i1), UL(t_v2i),
            UL(t_i1), UL(t_float));
      t_sample_p = type_add(NULL, TYPE_POINTER, 2, UL(fn), UL(0));
      fn = type_add(NULL, TYPE_FUNCTION, 2, UL(0), UL(t_void));
      t_discard_p = type_add(NULL, TYPE_POINTER, 2, UL(fn), UL(0));
   }
   module_says(ios);
}

/* What every module says of itself: the SDK it is for, that it is Metal
 * 1.1's AIR (1.8), and how it was compiled */
static void module_says(int ios)
{
   unsigned long sdk[2];
   unsigned v, flags, ident, version, language, options[3];
   sdk[0] = ios ? 14 : 11;
   sdk[1] = ios ? 2 : 1;
   v = md_node("isn", 2u, "SDK Version", 0u);
   /* (the pair is no node: the array of the two numbers itself) */
   mds[v].ops[4] = t_sdk;
   mds[v].ops[5] = REF_MODULE | const_in(module_consts, &module_const_count, sizeof(module_consts) / sizeof(module_consts[0]),
         t_sdk, CST_DATA, 2, sdk);
   flags = md_node("isi", 1u, "wchar_size", 4u);
   ident = md_node("s", "libretro vitaquake2 tools/shadergen");
   version = md_node("iii", 1u, 8u, 0u);
   language = md_node("siii", "Metal", 1u, 1u, 0u);
   options[0] = md_node("s", "air.compile.denorms_disable");
   options[1] = md_node("s", "air.compile.fast_math_enable");
   options[2] = md_node("s", "air.compile.framebuffer_fetch_disable");
   md_name("llvm.module.flags", 2, v, flags, 0);
   md_name("llvm.ident", 1, ident, 0, 0);
   md_name("air.version", 1, version, 0, 0);
   md_name("air.language_version", 1, language, 0, 0);
   md_name("air.compile_options", 3, options[0], options[1], options[2]);
}

static void function_add(const char *name, unsigned type, unsigned attrs)
{
   functions[function_count].name = name;
   functions[function_count].type = type;
   functions[function_count].attrs = attrs;
   function_count++;
}

static unsigned list_add(unsigned count, unsigned a, unsigned b, unsigned c, unsigned d)
{
   lists[list_count][0] = a;
   lists[list_count][1] = b;
   lists[list_count][2] = c;
   lists[list_count][3] = d;
   list_counts[list_count] = count;
   return ++list_count;
}

static unsigned long number_of(unsigned long ref)
{
   unsigned long at = ref & ~REF_LIST;
   switch (ref & REF_LIST)
   {
      case REF_FUNCTION: return at;
      case REF_MODULE:   return function_count + at;
      case REF_ARG:      return function_count + module_const_count + at;
      case REF_CONST:    return function_count + module_const_count + arg_count + at;
      default:           break;
   }
   return function_count + module_const_count + arg_count + const_count + at;
}

static void consts_write(const air_const *pool, unsigned count)
{
   unsigned long at;
   unsigned i, k, type = ~0u;
   if (!count)
      return;
   at = block_enter(BLOCK_CONSTANTS);
   for (i = 0; i < count; i++)
   {
      if (pool[i].type != type)
         rec(CST_SETTYPE, 1, UL(type = pool[i].type));
      rec_begin();
      for (k = 0; k < pool[i].count; k++)
         rec_op(pool[i].ops[k]);
      rec_end(pool[i].code);
   }
   block_exit(at);
}

/* what Apple's compiler says of every function it makes */
static const char *const function_says[11][2] =
{
   { "correctly-rounded-divide-sqrt-fp-math", "false" }, { "disable-tail-calls", "false" },
   { "less-precise-fpmad", "false" }, { "no-infs-fp-math", "true" }, { "no-jump-tables", "false" },
   { "no-nans-fp-math", "true" }, { "no-signed-zeros-fp-math", "true" }, { "no-trapping-math", "true" },
   { "stack-protector-buffer-size", "8" }, { "unsafe-fp-math", "true" }, { "use-soft-float", "false" }
};

/* The module as bitcode, in the wrapper Apple's systems have it in.
 * Returns its size. */
static unsigned module_write(unsigned char *out, const char *triple)
{
   static const char layout[] = "e-i64:64-v16:16-v24:32-v32:32-v48:64-v96:128-v192:256-v256:256-v512:512-v1024:1024-n8:16:32";
   static const char *const kinds[7] = { "dbg", "tbaa", "prof", "fpmath", "range", "tbaa.struct", "invariant.load" };
   unsigned long module, at, number;
   unsigned i, k, size;

   bs = out + 20;
   bs_bits = 0;
   bits('B', 8);
   bits('C', 8);
   bits(0xdec0ul, 16);
   module = block_enter_in(BLOCK_MODULE, 2);
   rec(1, 1, UL(1));

   at = block_enter(BLOCK_PARAMATTR_GROUP);
   for (i = 0; i < group_count; i++)
   {
      rec_begin();
      rec_op(i + 1);
      rec_op(groups[i].who);
      for (k = 0; k < groups[i].count; k++)
      {
         rec_op(0);
         rec_op(groups[i].attrs[k]);
      }
      for (k = 0; groups[i].strings && k < 11; k++)
      {
         rec_op(4);
         rec_text(function_says[k][0]);
         rec_op(0);
         rec_text(function_says[k][1]);
         rec_op(0);
      }
      rec_end(3);
   }
   block_exit(at);
   at = block_enter(BLOCK_PARAMATTR);
   for (i = 0; i < list_count; i++)
   {
      rec_begin();
      for (k = 0; k < list_counts[i]; k++)
         rec_op(lists[i][k]);
      rec_end(2);
   }
   block_exit(at);

   at = block_enter(BLOCK_TYPE);
   rec(1, 1, UL(type_count));
   for (i = 0; i < type_count; i++)
   {
      if (types[i].name)
      {
         rec_begin();
         rec_text(types[i].name);
         rec_end(TYPE_STRUCT_NAME);
      }
      rec_begin();
      for (k = 0; k < types[i].count; k++)
         rec_op(types[i].ops[k]);
      rec_end(types[i].code);
   }
   block_exit(at);

   rec_begin();
   rec_text(triple);
   rec_end(2);
   rec_begin();
   rec_text(layout);
   rec_end(3);
   /* type, calling convention, declared only, linkage, attributes, then
    * what a function here has none of */
   for (i = 0; i < function_count; i++)
      rec(8, 13, UL(functions[i].type), UL(0), UL(i ? 1 : 0), UL(0), UL(functions[i].attrs), UL(0), UL(0), UL(0), UL(0), UL(0),
            UL(0), UL(0), UL(0));
   consts_write(module_consts, module_const_count);

   at = block_enter(BLOCK_METADATA);
   for (i = 0; i < md_count; i++)
   {
      rec_begin();
      if (mds[i].text)
      {
         rec_text(mds[i].text);
         rec_end(1);
         continue;
      }
      for (k = 0; k < mds[i].count; k += 2)
      {
         rec_op(mds[i].ops[k]);
         rec_op(mds[i].ops[k] == t_md ? mds[i].ops[k + 1] : number_of(mds[i].ops[k + 1]));
      }
      rec_end(8);
   }
   for (i = 0; i < named_count; i++)
   {
      rec_begin();
      rec_text(named[i].name);
      rec_end(4);
      rec_begin();
      for (k = 0; k < named[i].count; k++)
         rec_op(named[i].nodes[k]);
      rec_end(10);
   }
   block_exit(at);
   at = block_enter(BLOCK_METADATA);
   for (i = 0; i < 7; i++)
   {
      rec_begin();
      rec_op(i);
      rec_text(kinds[i]);
      rec_end(6);
   }
   block_exit(at);

   at = block_enter(BLOCK_VALUE_SYMTAB);
   for (i = 0; i < function_count; i++)
   {
      rec_begin();
      rec_op(i);
      rec_text(functions[i].name);
      rec_end(1);
   }
   block_exit(at);

   at = block_enter(BLOCK_FUNCTION);
   rec(1, 1, UL(block_count));
   consts_write(consts, const_count);
   number = number_of(REF_INST);
   for (i = 0; i < inst_count; i++)
   {
      rec_begin();
      for (k = 0; k < insts[i].count; k++)
         rec_op((insts[i].refs >> k) & 1 ? number - number_of(insts[i].ops[k]) : insts[i].ops[k]);
      rec_end(insts[i].code);
      number += insts[i].value ? 1 : 0;
   }
   block_exit(at);
   block_exit(module);

   size = (unsigned)(bs_bits >> 3);
   put32(out, 0x0b17c0deul);
   put32(out + 4, 0);
   put32(out + 8, 20);
   put32(out + 12, size);
   put32(out + 16, 0xfffffffful);
   size += 20;
   while (size & 15)
      out[size++] = 0;
   return size;
}

/* --- SHA-256, which a library keeps of each function's bitcode --- */

static uint32_t rotr(uint32_t v, unsigned n) { return (v >> n) | (v << (32 - n)); }

static void sha256(const unsigned char *data, unsigned size, unsigned char *digest)
{
   static const uint32_t k[64] =
   {
      0x428a2f98ul, 0x71374491ul, 0xb5c0fbcful, 0xe9b5dba5ul, 0x3956c25bul, 0x59f111f1ul, 0x923f82a4ul, 0xab1c5ed5ul,
      0xd807aa98ul, 0x12835b01ul, 0x243185beul, 0x550c7dc3ul, 0x72be5d74ul, 0x80deb1feul, 0x9bdc06a7ul, 0xc19bf174ul,
      0xe49b69c1ul, 0xefbe4786ul, 0x0fc19dc6ul, 0x240ca1ccul, 0x2de92c6ful, 0x4a7484aaul, 0x5cb0a9dcul, 0x76f988daul,
      0x983e5152ul, 0xa831c66dul, 0xb00327c8ul, 0xbf597fc7ul, 0xc6e00bf3ul, 0xd5a79147ul, 0x06ca6351ul, 0x14292967ul,
      0x27b70a85ul, 0x2e1b2138ul, 0x4d2c6dfcul, 0x53380d13ul, 0x650a7354ul, 0x766a0abbul, 0x81c2c92eul, 0x92722c85ul,
      0xa2bfe8a1ul, 0xa81a664bul, 0xc24b8b70ul, 0xc76c51a3ul, 0xd192e819ul, 0xd6990624ul, 0xf40e3585ul, 0x106aa070ul,
      0x19a4c116ul, 0x1e376c08ul, 0x2748774cul, 0x34b0bcb5ul, 0x391c0cb3ul, 0x4ed8aa4aul, 0x5b9cca4ful, 0x682e6ff3ul,
      0x748f82eeul, 0x78a5636ful, 0x84c87814ul, 0x8cc70208ul, 0x90befffaul, 0xa4506cebul, 0xbef9a3f7ul, 0xc67178f2ul
   };
   uint32_t h[8], w[64], v[8], t1, t2;
   unsigned char block[64];
   unsigned at, i, total = size + 9;
   h[0] = 0x6a09e667ul; h[1] = 0xbb67ae85ul; h[2] = 0x3c6ef372ul; h[3] = 0xa54ff53aul;
   h[4] = 0x510e527ful; h[5] = 0x9b05688cul; h[6] = 0x1f83d9abul; h[7] = 0x5be0cd19ul;
   total = (total + 63) & ~63u;
   for (at = 0; at < total; at += 64)
   {
      for (i = 0; i < 64; i++)
      {
         unsigned p = at + i;
         block[i] = p < size ? data[p] : p == size ? 0x80 : 0;
      }
      if (at + 64 == total)
      {
         /* (the length in bits, of a message well under 2^29 bytes) */
         block[60] = (unsigned char)(size >> 21);
         block[61] = (unsigned char)(size >> 13);
         block[62] = (unsigned char)(size >> 5);
         block[63] = (unsigned char)(size << 3);
      }
      for (i = 0; i < 16; i++)
         w[i] = ((uint32_t)block[i * 4] << 24) | ((uint32_t)block[i * 4 + 1] << 16) | ((uint32_t)block[i * 4 + 2] << 8)
            | block[i * 4 + 3];
      for (i = 16; i < 64; i++)
         w[i] = w[i - 16] + (rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 7]
            + (rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10));
      memcpy(v, h, sizeof(v));
      for (i = 0; i < 64; i++)
      {
         t1 = v[7] + (rotr(v[4], 6) ^ rotr(v[4], 11) ^ rotr(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
         t2 = (rotr(v[0], 2) ^ rotr(v[0], 13) ^ rotr(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
         v[7] = v[6]; v[6] = v[5]; v[5] = v[4]; v[4] = v[3] + t1;
         v[3] = v[2]; v[2] = v[1]; v[1] = v[0]; v[0] = t1 + t2;
      }
      for (i = 0; i < 8; i++)
         h[i] += v[i];
   }
   for (i = 0; i < 32; i++)
      digest[i] = (unsigned char)(h[i / 4] >> (24 - 8 * (i % 4)));
}

/* --- the library --- */

static unsigned char *lib;
static unsigned lib_size;

static void lib_bytes(const void *data, unsigned size)
{
   memcpy(lib + lib_size, data, size);
   lib_size += size;
}

static void lib_number(unsigned long v, unsigned size)
{
   unsigned i;
   for (i = 0; i < size; i++)
      lib[lib_size++] = i < 4 ? (unsigned char)(v >> (8 * i)) : 0;
}

static void lib_tag(const char *name, unsigned size)
{
   lib_bytes(name, 4);
   lib_number(size, 2);
}

typedef struct air_attribute
{
   char name[24];
   unsigned index;
   unsigned type; /* 4, 5, 6: of two, three and four floats */
} air_attribute;

/* One function in a library, as Apple's metallib writes one: the list of
 * functions (name, stage, the hash and size of the bitcode, where its
 * parts are), what is public of it (a vertex function's attributes), what
 * is private (nothing), and the bitcode. The bitcode is at @out + 1024
 * already, and is moved into its place. Returns the library's size. */
static unsigned library_write(unsigned char *out, const char *name, int fragment, const air_attribute *attributes,
      unsigned attribute_count, unsigned code_size, int ios)
{
   const unsigned char *code = out + 1024;
   unsigned char digest[32];
   unsigned i, entry, entry_size, open, open_size, closed, closed_size, start;
   sha256(code, code_size, digest);
   lib = out;
   lib_size = 0;
   lib_bytes("MTLB", 4);
   /* the platform (the high bit: macOS), the container's version */
   lib_number(ios ? 0x0001 : 0x8001, 2);
   lib_number(2, 2);
   lib_number(2, 2);
   lib_number(0, 6);
   /* the library's size and its four parts', filled in below */
   lib_size += 72;
   entry = lib_size;
   lib_number(1, 4);
   lib_size += 4;
   lib_tag("NAME", (unsigned)strlen(name) + 1);
   lib_bytes(name, (unsigned)strlen(name) + 1);
   lib_tag("TYPE", 1);
   lib_number(fragment ? 1 : 0, 1);
   lib_tag("HASH", 32);
   lib_bytes(digest, 32);
   lib_tag("MDSZ", 8);
   lib_number(code_size, 8);
   lib_tag("OFFT", 24);
   lib_number(0, 24);
   lib_tag("VERS", 8);
   lib_number(1, 2);
   lib_number(8, 2);
   lib_number(1, 2);
   lib_number(1, 2);
   lib_bytes("ENDT", 4);
   entry_size = lib_size - entry - 4;
   put32(lib + entry + 4, entry_size);
   open = lib_size;
   lib_size += 4;
   if (attribute_count)
   {
      unsigned size = 2;
      for (i = 0; i < attribute_count; i++)
         size += (unsigned)strlen(attributes[i].name) + 3;
      lib_tag("VATT", size);
      lib_number(attribute_count, 2);
      for (i = 0; i < attribute_count; i++)
      {
         lib_bytes(attributes[i].name, (unsigned)strlen(attributes[i].name) + 1);
         lib_number(attributes[i].index | 0x8000, 2);
      }
      lib_tag("VATY", 2 + attribute_count);
      lib_number(attribute_count, 2);
      for (i = 0; i < attribute_count; i++)
         lib_number(attributes[i].type, 1);
   }
   lib_bytes("ENDT", 4);
   open_size = lib_size - open;
   put32(lib + open, open_size - 4);
   closed = lib_size;
   lib_number(4, 4);
   lib_bytes("ENDT", 4);
   while (lib_size & 15)
      lib[lib_size++] = 0;
   closed_size = lib_size - closed;
   start = lib_size;
   memmove(lib + start, code, code_size);
   lib_size += code_size;
   i = lib_size;
   lib_size = 16;
   lib_number(i, 8);
   lib_number(entry, 8);
   lib_number(entry_size, 8);
   lib_number(open, 8);
   lib_number(open_size, 8);
   lib_number(closed, 8);
   lib_number(closed_size, 8);
   lib_number(start, 8);
   lib_number(code_size, 8);
   return i;
}

static const char *triple_of(int ios) { return ios ? "air64-apple-ios9.0.0" : "air64-apple-macosx10.11.0"; }

/* an argument that is the constants: @index of the function's, the
 * buffer's number, how many rows the function reads */
static unsigned md_constants(unsigned index, unsigned buffer, unsigned rows)
{
   unsigned fields = md_node("iiiss", 0u, 16u, rows, "float4", "rows");
   return md_node("issisiissnsisissss", index, "air.buffer", "air.buffer_size", rows * 16, "air.location_index", buffer, 1u,
         "air.read", "air.struct_type_info", fields, "air.arg_type_size", rows * 16, "air.arg_type_align_size", 16u,
         "air.arg_type_name", "q2_constants", "air.arg_name", "constants");
}

/* --- the shaders --- */

/* What is drawn from a frame's own vertices, in vertex_ir.h's
 * operations: the position by the first four rows, texture coordinate and
 * colour as they are */
static unsigned base_ir(ir_op *ops, const ir_input **inputs, unsigned *input_count)
{
   static const ir_input in_base[3] = { { "POSITION", 0, 3 }, { "COLOR", 0, 4 }, { "TEXCOORD", 0, 2 } };
   unsigned n = 0, i;
   memset(ops, 0, IR_MAX_OPS * sizeof(*ops));
   for (i = 0; i < 3; i++, n++)
   {
      ops[n].op = IR_INPUT;
      ops[n].b = i;
   }
   for (i = 0; i < 4; i++, n++)
   {
      ops[n].op = IR_ROW;
      ops[n].b = 1;
      ops[n].c = 2;
      ops[n].d = i;
   }
   for (i = 0; i < 4; i++, n++)
   {
      ops[n].op = IR_OUTPUT;
      ops[n].b = i;
      ops[n].c = 3 + i;
   }
   for (i = 0; i < 6; i++, n += 2)
   {
      ops[n].op = IR_INPUT;
      ops[n].a = i < 2 ? 2 : 1;
      ops[n].b = i < 2 ? i : i - 2;
      ops[n + 1].op = IR_OUTPUT;
      ops[n + 1].a = i < 2 ? 1 : 2;
      ops[n + 1].b = ops[n].b;
      ops[n + 1].c = n;
   }
   *inputs = in_base;
   *input_count = 3;
   return n;
}

/* A vertex shader: of a frame's own vertices (VERTEX_BASE), or one of
 * vertex_ir.c's. Position, texture coordinate and colour are its results:
 * no motion vectors are drawn, and an input only those would read - the
 * poses a model had the frame before - is no argument of the function. Its
 * attributes keep the numbers the inputs have. */
unsigned air_vertex_kind(unsigned char *out, int kind, int ios)
{
   static const char *const names[VERTEX_KINDS] = { "q2_vs", "q2_vs_warp", "q2_vs_model", "q2_vs_particle" };
   static const char *const floats[5] = { NULL, NULL, "float2", "float3", "float4" };
   static ir_op ops[IR_MAX_OPS];
   static unsigned long v[IR_MAX_OPS], table_row[IR_MAX_OPS];
   static unsigned char live[IR_MAX_OPS];
   unsigned long rows[96], parts[3][4], whole[3], result;
   const ir_input *inputs;
   unsigned input_count, count, i, k, fn, group, in_nodes[8], out_nodes[3], entry;
   air_attribute attributes[5];
   unsigned types_of[5], arg_of[5], args = 0;
   int reads[5];

   count = kind == VERTEX_BASE ? base_ir(ops, &inputs, &input_count) : vertex_ir(kind, ops, &inputs, &input_count);
   /* what the three results come of: the rest (where the vertex was) is
    * not written */
   memset(live, 0, sizeof(live));
   memset(reads, 0, sizeof(reads));
   for (i = count; i-- > 0;)
   {
      const ir_op *o = &ops[i];
      if (o->op == IR_OUTPUT)
      {
         if (o->a < 3)
            live[o->c] = 1;
         continue;
      }
      if (live[i] && o->op == IR_INPUT)
         reads[o->a] = 1;
      if (!live[i] || o->op == IR_INPUT || o->op == IR_CONST || o->op == IR_NUMBER)
         continue;
      live[o->a] = 1;
      if (o->op != IR_TABLE && o->op != IR_FLOOR && o->op != IR_ABS)
         live[o->b] = 1;
      if (o->op == IR_LESS || o->op == IR_ROW)
         live[o->c] = 1;
   }
   for (i = 0; i < input_count; i++)
      if (reads[i])
         arg_of[i] = args++;

   module_begin(0, ios, vertex_rows[kind]);
   types_of[2] = t_v2;
   types_of[3] = t_v3;
   types_of[4] = t_v4;
   t_result = type_add(NULL, TYPE_STRUCT_ANON, 4, UL(1), UL(t_v4), UL(t_v2), UL(t_v4));
   {
      air_type *t;
      fn = type_add(NULL, TYPE_FUNCTION, 2, UL(0), UL(t_result));
      t = &types[fn];
      for (i = 0; i < input_count; i++)
         if (reads[i])
            t->ops[t->count++] = types_of[inputs[i].columns];
      t->ops[t->count++] = t_block_p;
   }
   t_entry_p = type_add(NULL, TYPE_POINTER, 2, UL(fn), UL(0));
   arg_count = args + 1;
   /* (the constants are read, and not kept) */
   group = group_add(args + 1, 0, 2, ATTR_NOCAPTURE, ATTR_READONLY, 0);
   k = group_add(0xfffffffful, 1, 1, ATTR_NOUNWIND, 0, 0);
   function_add(names[kind], t_entry_p, list_add(2, group, k, 0, 0));
   memset(rows, 0, sizeof(rows));
   memset(table_row, 0, sizeof(table_row));
   memset(parts, 0, sizeof(parts));
#define ROW(r) (rows[r] ? rows[r] : (rows[r] = row_at(args, const_int(t_i64, (r)))))
   for (i = 0; i < count; i++)
   {
      const ir_op *o = &ops[i];
      unsigned long a, b, c;
      if (o->op == IR_OUTPUT)
      {
         if (o->a < 3)
            parts[o->a][o->b] = v[o->c];
         continue;
      }
      if (!live[i])
         continue;
      switch (o->op)
      {
         case IR_INPUT:
            v[i] = part(REF_ARG | arg_of[o->a], o->b);
            break;
         case IR_CONST:
            a = ROW(o->a);
            v[i] = part(a, o->b);
            break;
         case IR_TABLE:
            if (!table_row[o->a])
            {
               a = convert(CAST_FPTOSI, v[o->a], t_i32);
               b = const_int(t_i32, TABLE_ROW);
               a = inst(INST_BINOP, 1, 3, 3, a, b, UL(BIN_ADD));
               a = convert(CAST_SEXT, a, t_i64);
               table_row[o->a] = row_at(args, a);
            }
            v[i] = part(table_row[o->a], o->b);
            break;
         case IR_NUMBER:
            v[i] = const_float(o->f);
            break;
         case IR_ADD:
            v[i] = binop(BIN_ADD, v[o->a], v[o->b]);
            break;
         case IR_SUB:
            v[i] = binop(BIN_SUB, v[o->a], v[o->b]);
            break;
         case IR_MUL:
            v[i] = binop(BIN_MUL, v[o->a], v[o->b]);
            break;
         case IR_MAX:
            a = compare(FCMP_OGT, v[o->a], v[o->b]);
            v[i] = choose(a, v[o->a], v[o->b]);
            break;
         case IR_FLOOR:
            /* cut towards nought, and one less where that is above */
            a = convert(CAST_FPTOSI, v[o->a], t_i32);
            a = convert(CAST_SITOFP, a, t_float);
            b = compare(FCMP_OGT, a, v[o->a]);
            c = const_float(1.0f);
            c = binop(BIN_SUB, a, c);
            v[i] = choose(b, c, a);
            break;
         case IR_ABS:
            a = const_float(0.0f);
            a = compare(FCMP_OLT, v[o->a], a);
            b = const_float(-0.0f);
            b = binop(BIN_SUB, b, v[o->a]);
            v[i] = choose(a, b, v[o->a]);
            break;
         case IR_LESS:
            a = const_float(0.0f);
            a = compare(FCMP_OLT, v[o->a], a);
            v[i] = choose(a, v[o->b], v[o->c]);
            break;
         case IR_ROW:
            a = ROW(o->d);
            b = part(a, 0);
            b = binop(BIN_MUL, b, v[o->a]);
            c = part(a, 1);
            c = binop(BIN_MUL, c, v[o->b]);
            b = binop(BIN_ADD, b, c);
            c = part(a, 2);
            c = binop(BIN_MUL, c, v[o->c]);
            b = binop(BIN_ADD, b, c);
            c = part(a, 3);
            v[i] = binop(BIN_ADD, b, c);
            break;
         default:
            break;
      }
   }
#undef ROW
   whole[0] = vector(t_v4, parts[0], 4);
   whole[1] = vector(t_v2, parts[1], 2);
   whole[2] = vector(t_v4, parts[2], 4);
   result = const_make(t_result, CST_UNDEF, 0, NULL);
   for (i = 0; i < 3; i++)
      result = inst(INST_INSERTVAL, 1, 3, 3, result, whole[i], UL(i));
   inst(INST_RET, 0, 1, 1, result);

   for (i = 0; i < input_count; i++)
   {
      char name[24];
      air_attribute *a = &attributes[arg_of[i]];
      if (!reads[i])
         continue;
      sprintf(name, "a_%s%u", inputs[i].name, inputs[i].index);
      for (k = 2; name[k]; k++)
         if (name[k] >= 'A' && name[k] <= 'Z')
            name[k] = (char)(name[k] - 'A' + 'a');
      strcpy(a->name, name);
      a->index = i;
      a->type = inputs[i].columns + 2;
      in_nodes[arg_of[i]] = md_node("issiissss", arg_of[i], "air.vertex_input", "air.location_index", i, 1u,
            "air.arg_type_name", floats[inputs[i].columns], "air.arg_name", name);
   }
   in_nodes[args] = md_constants(args, AIR_VERTEX_BUFFER, vertex_rows[kind]);
   out_nodes[0] = md_node("sssss", "air.position", "air.arg_type_name", "float4", "air.arg_name", "position");
   out_nodes[1] = md_node("ssssss", "air.vertex_output", "generated(4v_uvDv2_f)", "air.arg_type_name", "float2", "air.arg_name",
         "v_uv");
   out_nodes[2] = md_node("ssssss", "air.vertex_output", "generated(7v_colorDv4_f)", "air.arg_type_name", "float4",
         "air.arg_name", "v_color");
   i = md_list(out_nodes, 3);
   k = md_list(in_nodes, args + 1);
   entry = md_node("fnn", i, k);
   md_name("air.vertex", 1, entry, 0, 0);
   i = module_write(out + 1024, triple_of(ios));
   return library_write(out, names[kind], 0, attributes, args, i, ios);
}

/* The fragment shader: the texture by the colour, and nothing where its
 * alpha is no more than the reference */
unsigned air_fragment(unsigned char *out, int ios)
{
   unsigned long misc, texel, colour, keep, falses, none, bias, alpha, reference;
   unsigned in_nodes[5], out_node, entry, i, k, groups_of[4], sample, discard;
   module_begin(1, ios, vertex_rows[VERTEX_BASE]);
   arg_count = 5;
   block_count = 3;
   for (i = 0; i < 3; i++)
      groups_of[i] = group_add(3 + i, 0, 2, ATTR_NOCAPTURE, ATTR_READONLY, 0);
   groups_of[3] = group_add(0xfffffffful, 1, 2, ATTR_NODUPLICATE, ATTR_NOUNWIND, 0);
   function_add("q2_fs", t_entry_p, list_add(4, groups_of[0], groups_of[1], groups_of[2], groups_of[3]));
   for (i = 0; i < 2; i++)
      groups_of[i] = group_add(1 + i, 0, 2, ATTR_NOCAPTURE, ATTR_READONLY, 0);
   groups_of[2] = group_add(0xfffffffful, 0, 3, ATTR_NODUPLICATE, ATTR_NOUNWIND, ATTR_READONLY);
   sample = list_add(3, groups_of[0], groups_of[1], groups_of[2], 0);
   function_add("air.sample_texture_2d.v4f32", t_sample_p, sample);
   groups_of[0] = group_add(0xfffffffful, 0, 2, ATTR_NODUPLICATE, ATTR_NOUNWIND, 0);
   discard = list_add(1, groups_of[0], 0, 0, 0);
   function_add("air.discard_fragment", t_discard_p, discard);

   misc = row_at(2, const_int(t_i64, 8));
   falses = const_int(t_i1, 0);
   none = const_make(t_v2i, CST_NULL, 0, NULL);
   bias = part(misc, 3);
   texel = inst(INST_CALL, 1, 0x3fc, 10, UL(sample), UL(0), REF_FUNCTION | 1, REF_ARG | 3, REF_ARG | 4, REF_ARG | 0, falses,
         none, falses, bias);
   colour = binop(BIN_MUL, texel, REF_ARG | 1);
   alpha = part(colour, 3);
   reference = part(misc, 2);
   keep = compare(FCMP_OGT, alpha, reference);
   /* (the blocks: 0 this one, 1 the one that draws, 2 the one that does
    * not) */
   inst(INST_BR, 0, 4, 3, UL(1), UL(2), keep);
   inst(INST_RET, 0, 1, 1, colour);
   inst(INST_CALL, 0, 4, 3, UL(discard), UL(0), REF_FUNCTION | 2);
   inst(INST_RET, 0, 1, 1, const_make(t_v4, CST_NULL, 0, NULL));

   in_nodes[0] = md_node("issssssss", 0u, "air.fragment_input", "generated(4v_uvDv2_f)", "air.center", "air.perspective",
         "air.arg_type_name", "float2", "air.arg_name", "v_uv");
   in_nodes[1] = md_node("issssssss", 1u, "air.fragment_input", "generated(7v_colorDv4_f)", "air.center", "air.perspective",
         "air.arg_type_name", "float4", "air.arg_name", "v_color");
   in_nodes[2] = md_constants(2, 0, vertex_rows[VERTEX_BASE]);
   in_nodes[3] = md_node("issiisssss", 3u, "air.texture", "air.location_index", 0u, 1u, "air.sample", "air.arg_type_name",
         "texture2d<float, sample>", "air.arg_name", "u_tex");
   in_nodes[4] = md_node("issiissss", 4u, "air.sampler", "air.location_index", 0u, 1u, "air.arg_type_name", "sampler",
         "air.arg_name", "u_texSampler");
   out_node = md_node("siss", "air.render_target", 0u, "air.arg_type_name", "float4");
   i = md_list(&out_node, 1);
   k = md_list(in_nodes, 5);
   entry = md_node("fnn", i, k);
   md_name("air.fragment", 1, entry, 0, 0);
   i = module_write(out + 1024, triple_of(ios));
   return library_write(out, "q2_fs", 1, NULL, 0, i, ios);
}
