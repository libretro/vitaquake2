#version 450
/* The level's water, and its faces in one colour: tools/shadergen's. The
 * rows from 10 on are more[] */
layout (location = 0) in vec3 position;
layout (location = 1) in vec2 coord;

layout (location = 0) out vec4 out_colour;
layout (location = 1) out vec2 out_coord;

layout (std140, binding = 0) uniform transform
{
   vec4 rows[4];
   vec4 more[68];
};

float table(float i)
{
   int n = int(i);
   return more[4 + (n >> 2)][n & 3];
}

float warp_of(float o)
{
   float x = o * 5.09295818;
   float at = x + more[0].y;
   /* (cut towards nought, as C makes an integer) */
   float i = x + more[0].z < 0.0 ? -floor(-at) : floor(at);
   i -= floor(i * 0.00390625) * 256.0;
   return table(i) * more[0].x;
}

void main()
{
   vec4 p = vec4(position, 1.0);
   gl_Position = vec4(dot(rows[0], p), dot(rows[1], p), dot(rows[2], p), dot(rows[3], p));
   out_colour = more[1];
   out_coord = vec2((coord.x + warp_of(coord.y) + more[0].w) * more[2].x, (coord.y + warp_of(coord.x)) * more[2].x);
}
