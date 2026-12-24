#version 450
/* The pixel shader tools/shadergen writes for the other APIs, less the
 * motion vectors and the mip bias, which are the upscalers' */
layout (location = 0) in vec4 colour;
layout (location = 1) in vec2 coord;

layout (location = 0) out vec4 target;

layout (binding = 0) uniform sampler2D picture;

layout (std140, binding = 1) uniform fragment
{
   float alpha_reference;
};

void main()
{
   vec4 c = texture(picture, coord) * colour;
   if (c.a <= alpha_reference)
      discard;
   target = c;
}
