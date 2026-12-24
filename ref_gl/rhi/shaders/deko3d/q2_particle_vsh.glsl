#version 450
/* A corner of a particle, which is an instance: tools/shadergen's. The
 * rows from 10 on are more[] */
layout (location = 0) in vec2 corner;
layout (location = 1) in vec3 position;
layout (location = 2) in vec4 colour;

layout (location = 0) out vec4 out_colour;
layout (location = 1) out vec2 out_coord;

layout (std140, binding = 0) uniform transform
{
   vec4 rows[4];
   vec4 more[68];
};

void main()
{
   float away = dot(position - more[3].xyz, more[2].xyz);
   float size = away < 20.0 ? 1.0 : 1.0 + away * 0.004;
   vec4 p = vec4(position + (corner.x * more[0].xyz + corner.y * more[1].xyz) * size, 1.0);
   gl_Position = vec4(dot(rows[0], p), dot(rows[1], p), dot(rows[2], p), dot(rows[3], p));
   out_colour = colour;
   out_coord = corner + 0.0625;
}
