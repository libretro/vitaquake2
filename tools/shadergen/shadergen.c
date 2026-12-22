/*
 * The renderers' shaders, written as the bytecode each API takes: SPIR-V
 * for Vulkan, DXBC (shader model 4) for Direct3D 11 and DXIL (shader
 * model 6.0) for Direct3D 12. There is no shading-language source and no
 * shader compiler: this program emits the instructions themselves, and
 * the core embeds what it writes (ref_gl/rhi/shaders/).
 *
 * The one vertex shader and one pixel shader, with the batch's ten rows
 * of constants c[0..9] (rhi.h):
 *
 *   vertex:  p        = (position, 1)
 *            clip     = (c0.p, c1.p, c2.p, c3.p)
 *            now.xyz  = (clip.x - c8.x * clip.w, clip.y - c8.y * clip.w, clip.w)
 *            before   = (c4.p, c5.p, c7.p)
 *            texcoord and colour pass through
 *   pixel:   colour   = texture(texcoord, bias c8.w) * colour
 *            discard when colour.a <= c8.z
 *            target 0 = colour
 *            motion   = before.xy / before.z - now.xy / now.z
 *            target 1 = (motion * c9.x + c9.y, c9.y, c9.z)
 *            target 2 = the position's depth (Direct3D 12 only, where the
 *                       upscaler is handed a picture of the depth; on
 *                       Vulkan it reads the depth image itself)
 *                       (the motion vectors: only in the shader drawn
 *                       with while an upscaler takes the frames)
 *
 *   shadergen update DIR    writes DIR/q2_spv.inc, q2_dxbc.inc, q2_dxil.inc
 *   shadergen check DIR     fails unless they are what it would write
 *   shadergen dump DIR      the shaders as loose binaries, for validators
 */
#include "shadergen.h"

#define SLOT 16384
static unsigned char bytes[3 * SLOT];
static uint32_t words[3 * SLOT / 4];

typedef struct blob
{
   const char *name;
   const void *data;
   unsigned count;
} blob;

static int emit_text(char *text, size_t room, const char *what, const char *made, const blob *blobs, int as_words)
{
   size_t at = 0;
   unsigned i, k;
   at += sprintf(text + at, "/* %s. Written by tools/shadergen (%s): do not edit;\n"
         " * change the generator and run `shadergen update`. */\n", what, made);
   for (k = 0; k < 3; k++)
   {
      at += sprintf(text + at, "static const %s %s[%u] =\n{", as_words ? "uint32_t" : "unsigned char", blobs[k].name, blobs[k].count);
      for (i = 0; i < blobs[k].count; i++)
      {
         if (at + 64 > room)
            return -1;
         if (as_words)
            at += sprintf(text + at, "%s0x%08x%s", i % 6 ? " " : "\n   ", (unsigned)((const uint32_t *)blobs[k].data)[i],
                  i + 1 < blobs[k].count ? "," : "");
         else
            at += sprintf(text + at, "%s0x%02x%s", i % 12 ? " " : "\n   ", ((const unsigned char *)blobs[k].data)[i],
                  i + 1 < blobs[k].count ? "," : "");
      }
      at += sprintf(text + at, "\n};\n");
   }
   return (int)at;
}

static int file_sync(const char *dir, const char *file, const char *text, int size, int check)
{
   char path[1024];
   FILE *f;
   sprintf(path, "%s/%s", dir, file);
   if (check)
   {
      static char have[1 << 20];
      size_t got;
      f = fopen(path, "rb");
      if (!f)
      {
         fprintf(stderr, "shadergen: %s is missing\n", path);
         return 1;
      }
      got = fread(have, 1, sizeof(have), f);
      fclose(f);
      if (got != (size_t)size || memcmp(have, text, got))
      {
         fprintf(stderr, "shadergen: %s is not what the generator writes\n", path);
         return 1;
      }
      return 0;
   }
   f = fopen(path, "wb");
   if (!f || fwrite(text, 1, (size_t)size, f) != (size_t)size)
   {
      fprintf(stderr, "shadergen: cannot write %s\n", path);
      return 1;
   }
   fclose(f);
   return 0;
}

static void dump(const char *dir, const char *file, const void *data, unsigned size)
{
   char path[1024];
   FILE *f;
   sprintf(path, "%s/%s", dir, file);
   f = fopen(path, "wb");
   if (f)
   {
      fwrite(data, 1, size, f);
      fclose(f);
   }
}

int main(int argc, char **argv)
{
   static char text[1 << 20];
   static const char *const files[3][3] =
   {
      { "q2_vs.spv", "q2_fs.spv", "q2_fs_motion.spv" },
      { "q2_vs.dxbc", "q2_ps.dxbc", "q2_ps_motion.dxbc" },
      { "q2_vs.dxil", "q2_ps.dxil", "q2_ps_motion.dxil" }
   };
   blob blobs[3];
   int check, dumping, size, fails = 0, k;
   if (argc != 3 || (strcmp(argv[1], "update") && strcmp(argv[1], "check") && strcmp(argv[1], "dump")))
   {
      fprintf(stderr, "usage: shadergen update|check|dump DIR\n");
      return 2;
   }
   check = !strcmp(argv[1], "check");
   dumping = !strcmp(argv[1], "dump");

   blobs[0].name = "q2_vs_spv";
   blobs[0].data = words;
   blobs[0].count = spirv_vertex(words);
   blobs[1].name = "q2_fs_spv";
   blobs[1].data = words + SLOT / 4;
   blobs[1].count = spirv_fragment(words + SLOT / 4, 0);
   blobs[2].name = "q2_fs_motion_spv";
   blobs[2].data = words + 2 * SLOT / 4;
   blobs[2].count = spirv_fragment(words + 2 * SLOT / 4, 1);
   if (dumping)
   {
      for (k = 0; k < 3; k++)
         dump(argv[2], files[0][k], blobs[k].data, blobs[k].count * 4);
   }
   else
   {
      size = emit_text(text, sizeof(text), "The Vulkan renderer's shaders as SPIR-V 1.0", "spirv_gen.c", blobs, 1);
      fails += file_sync(argv[2], "q2_spv.inc", text, size, check);
   }

   blobs[0].name = "q2_vs_dxbc";
   blobs[0].data = bytes;
   blobs[0].count = dxbc_vertex(bytes);
   blobs[1].name = "q2_ps_dxbc";
   blobs[1].data = bytes + SLOT;
   blobs[1].count = dxbc_pixel(bytes + SLOT, 0);
   blobs[2].name = "q2_ps_motion_dxbc";
   blobs[2].data = bytes + 2 * SLOT;
   blobs[2].count = dxbc_pixel(bytes + 2 * SLOT, 1);
   if (dumping)
   {
      for (k = 0; k < 3; k++)
         dump(argv[2], files[1][k], blobs[k].data, blobs[k].count);
   }
   else
   {
      size = emit_text(text, sizeof(text), "The Direct3D 11 and 12 renderers' shaders as DXBC, shader model 4.0", "dxbc_gen.c", blobs, 0);
      fails += file_sync(argv[2], "q2_dxbc.inc", text, size, check);
   }

   blobs[0].name = "q2_vs_dxil";
   blobs[0].count = dxil_vertex(bytes);
   blobs[1].name = "q2_ps_dxil";
   blobs[1].count = dxil_pixel(bytes + SLOT, 0);
   blobs[2].name = "q2_ps_motion_dxil";
   blobs[2].count = dxil_pixel(bytes + 2 * SLOT, 1);
   if (dumping)
   {
      for (k = 0; k < 3; k++)
         dump(argv[2], files[2][k], blobs[k].data, blobs[k].count);
   }
   else
   {
      size = emit_text(text, sizeof(text), "The Direct3D 12 renderer's shaders as DXIL, shader model 6.0", "dxil_gen.c", blobs, 0);
      fails += file_sync(argv[2], "q2_dxil.inc", text, size, check);
   }
   return fails ? 1 : 0;
}
