#version 450
/* The vertex shader tools/shadergen writes for the other APIs, less the
 * motion vectors: clip = rows . (position, 1) */
layout (location = 0) in vec3 position;
layout (location = 1) in vec4 colour;
layout (location = 2) in vec2 coord;

layout (location = 0) out vec4 out_colour;
layout (location = 1) out vec2 out_coord;

layout (std140, binding = 0) uniform transform
{
   vec4 rows[4];
};

void main()
{
   vec4 p = vec4(position, 1.0);
   gl_Position = vec4(dot(rows[0], p), dot(rows[1], p), dot(rows[2], p), dot(rows[3], p));
   out_colour = colour;
   out_coord = coord;
}
