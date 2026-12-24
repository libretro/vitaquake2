#version 450
/* A model between two of its poses: tools/shadergen's, less the motion
 * vectors. The rows from 10 on are more[] */
layout (location = 0) in vec2 coord;
layout (location = 1) in vec4 pose;
layout (location = 2) in vec4 old_pose;

layout (location = 0) out vec4 out_colour;
layout (location = 1) out vec2 out_coord;

layout (std140, binding = 0) uniform transform
{
   vec4 rows[4];
   vec4 more[68];
};

void main()
{
   vec4 p = vec4(more[0].xyz + old_pose.xyz * more[2].xyz + pose.xyz * more[1].xyz, 1.0);
   int n = int(floor(pose.w * 255.0 + 0.5));
   vec3 light = more[4 + (n >> 2)][n & 3] * more[3].xyz;
   gl_Position = vec4(dot(rows[0], p), dot(rows[1], p), dot(rows[2], p), dot(rows[3], p));
   out_colour = vec4(floor(clamp(light, 0.0, 1.0) * 255.0 + 0.5) * (1.0 / 255.0), more[0].w);
   out_coord = coord;
}
