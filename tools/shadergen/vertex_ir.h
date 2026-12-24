#ifndef VERTEX_IR_H
#define VERTEX_IR_H

/* The vertex shaders of what is drawn from where it lies on the GPU (the
 * top of shadergen.c), once, as a list of operations on single numbers
 * that each language's generator writes out in its own instructions. */

enum { VERTEX_BASE, VERTEX_WARP, VERTEX_MODEL, VERTEX_PARTICLE, VERTEX_KINDS };

/* the rows of constants a kind reads, and the first of its table's */
#define TABLE_ROW 14
extern const unsigned vertex_rows[VERTEX_KINDS];

typedef struct ir_input
{
   const char *name;
   unsigned index, columns;
} ir_input;

enum
{
   IR_INPUT,   /* component b of input a */
   IR_CONST,   /* component b of row a */
   IR_TABLE,   /* component b of row TABLE_ROW + value a, a whole number */
   IR_NUMBER,  /* f */
   IR_ADD, IR_SUB, IR_MUL, IR_MAX, IR_FLOOR, IR_ABS,
   IR_LESS,    /* value a < 0 ? value b : value c */
   IR_ROW,     /* row d . (values a, b, c, 1) */
   IR_OUTPUT   /* component b of output a is value c: no value */
};

typedef struct ir_op
{
   unsigned op, a, b, c, d;
   float f;
} ir_op;

#define IR_MAX_OPS 256
/* @kind's operations into @ops (an operation's place is its value), and
 * its inputs; returns how many there are */
unsigned vertex_ir(int kind, ir_op *ops, const ir_input **inputs, unsigned *input_count);

#endif
