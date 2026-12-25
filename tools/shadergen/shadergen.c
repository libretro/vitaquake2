/*
 * The renderers' shaders, written as the bytecode each API takes: SPIR-V
 * for Vulkan, DXBC (shader model 4) for Direct3D 11, DXIL (shader model
 * 6.0) for Direct3D 12, Direct3D 9's own and AIR (in a library, for iOS
 * and tvOS and for macOS) for Metal. There is no shading-language
 * source and no shader compiler: this program emits the instructions
 * themselves, and the core embeds what it writes (ref_gl/rhi/shaders/).
 *
 * What the CPU writes each frame is drawn by one vertex shader and one
 * pixel shader, with the batch's ten rows of constants c[0..9] (rhi.h):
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
 * What lies on the GPU has three more vertex shaders, before the same
 * pixel shader (vertex_ir.c; d3d9_gen.c; for OpenGL ref_gl/gl_gpu.c). The
 * rows after the ten are theirs, and table(i) is number i of rows 14 on:
 *
 *   warp:    a level's water, and its faces in one colour:
 *            of(o)    = c10.x * table(whole(o * 0.125 * 256 / 2pi + time) & 255)
 *            texcoord = ((s + of(t) + c10.w) * c12.x, (t + of(s)) * c12.x)
 *            colour   = c11
 *            (time is c10.y, less whole turns, and c10.z as it is)
 *   model:   two poses of a model, bytes as 0..1, a normal's number last:
 *            position = c10.xyz + pose1.xyz * c12.xyz + pose0.xyz * c11.xyz
 *            before     the same of poses 2 and 3 with c55, c57 and c56
 *            colour   = (table(the normal of pose0) * c13.xyz, c10.w)
 *   particle: a corner, (0,0), (1,0) or (0,1), of an instance:
 *            away     = (position - c13).c12
 *            size     = away < 20 ? 1 : 1 + away * 0.004
 *            position + (corner.x * c10 + corner.y * c11) * size
 *            texcoord = corner + 1/16
 *
 *   shadergen update DIR    writes DIR/q2_spv.inc, q2_dxbc.inc, q2_dxil.inc,
 *                           q2_d3d9.inc and q2_air.inc
 *   shadergen check DIR     fails unless they are what it would write
 *   shadergen dump DIR      the shaders as loose binaries, for validators
 *                           (Metal's: each library, and the bitcode in it)
 */
#include "shadergen.h"
#include "vertex_ir.h"

#define SLOT 32768
#define SHADERS 6
static unsigned char bytes[SHADERS * SLOT];
static uint32_t words[SHADERS * SLOT / 4];

typedef struct blob
{
   const char *name;
   const void *data;
   unsigned count;
} blob;

/* (@what NULL: the arrays alone) */
static int emit_text(char *text, size_t room, const char *what, const char *made, const blob *blobs, unsigned n, int as_words)
{
   size_t at = 0;
   unsigned i, k;
   if (what)
      at += sprintf(text + at, "/* %s. Written by tools/shadergen (%s): do not edit;\n"
            " * change the generator and run `shadergen update`. */\n", what, made);
   for (k = 0; k < n; k++)
   {
      at += sprintf(text + at, "static const %s %s[%u] =\n{", as_words ? "uint32_t" : "unsigned char", blobs[k].name, blobs[k].count);
      for (i = 0; i < blobs[k].count; i++)
      {
         if (at + 64 > room)
         {
            fprintf(stderr, "shadergen: no room for %s\n", what);
            exit(1);
         }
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

/* One include, or (@dumping) its shaders as files */
static int include(const char *dir, const char *file, const char *what, const char *made, const char *extension,
      const blob *blobs, unsigned n, int as_words, int check, int dumping)
{
   static char text[1 << 20];
   char name[64];
   unsigned k;
   int size;
   for (k = 0; k < n && dumping; k++)
   {
      /* (q2_vs_model_spv: q2_vs_model.spv) */
      strcpy(name, blobs[k].name);
      *strrchr(name, '_') = '\0';
      strcat(name, extension);
      dump(dir, name, blobs[k].data, blobs[k].count * (as_words ? 4 : 1));
   }
   if (dumping)
      return 0;
   size = emit_text(text, sizeof(text), what, made, blobs, n, as_words);
   return file_sync(dir, file, text, size, check);
}

/* Metal's: each library twice, for iOS and tvOS and for macOS, of which a
 * build has one */
#define AIR_SHADERS 5
static unsigned char air_bytes[2][AIR_SHADERS][SLOT];

static int include_air(const char *dir, int check, int dumping)
{
   static const char *const air_names[2][AIR_SHADERS] =
   {
      { "q2_vs_air", "q2_fs_air", "q2_vs_warp_air", "q2_vs_model_air", "q2_vs_particle_air" },
      /* (dumped under these) */
      { "q2_vs_ios_air", "q2_fs_ios_air", "q2_vs_warp_ios_air", "q2_vs_model_ios_air", "q2_vs_particle_ios_air" }
   };
   static char text[1 << 20];
   blob blobs[2][AIR_SHADERS];
   int ios, k, size;
   for (ios = 0; ios < 2; ios++)
      for (k = 0; k < AIR_SHADERS; k++)
      {
         unsigned char *at = air_bytes[ios][k];
         blobs[ios][k].name = air_names[dumping ? ios : 0][k];
         blobs[ios][k].data = at;
         blobs[ios][k].count = k == 1 ? air_fragment(at, ios) : air_vertex_kind(at, k ? k - 1 : 0, ios);
      }
   if (dumping)
   {
      /* (and the bitcode by itself, the last of a library's parts: where
       * it is and how much are the last two numbers of the header) */
      include(dir, NULL, NULL, NULL, ".metallib", blobs[0], AIR_SHADERS, 0, 0, 1);
      include(dir, NULL, NULL, NULL, ".metallib", blobs[1], AIR_SHADERS, 0, 0, 1);
      for (ios = 0; ios < 2; ios++)
         for (k = 0; k < AIR_SHADERS; k++)
         {
            const unsigned char *lib = air_bytes[ios][k];
            blobs[ios][k].data = lib + (lib[72] | (lib[73] << 8) | (lib[74] << 16));
            blobs[ios][k].count = lib[80] | (lib[81] << 8) | (lib[82] << 16);
         }
      include(dir, NULL, NULL, NULL, ".air.bc", blobs[0], AIR_SHADERS, 0, 0, 1);
      include(dir, NULL, NULL, NULL, ".air.bc", blobs[1], AIR_SHADERS, 0, 0, 1);
      return 0;
   }
   size = sprintf(text, "/* The Metal renderer's shaders as AIR, of Metal 1.1 (macOS 10.11, iOS 9, tvOS 9),\n"
         " * a library a function. Written by tools/shadergen (air_gen.c): do not edit;\n"
         " * change the generator and run `shadergen update`. */\n#if TARGET_OS_IPHONE\n");
   size += emit_text(text + size, sizeof(text) - (size_t)size, NULL, NULL, blobs[1], AIR_SHADERS, 0);
   size += sprintf(text + size, "#else\n");
   size += emit_text(text + size, sizeof(text) - (size_t)size, NULL, NULL, blobs[0], AIR_SHADERS, 0);
   size += sprintf(text + size, "#endif\n");
   return file_sync(dir, "q2_air.inc", text, size, check);
}

int main(int argc, char **argv)
{
   static const char *const names[4][SHADERS] =
   {
      { "q2_vs_spv", "q2_fs_spv", "q2_fs_motion_spv", "q2_vs_warp_spv", "q2_vs_model_spv", "q2_vs_particle_spv" },
      { "q2_vs_dxbc", "q2_ps_dxbc", "q2_ps_motion_dxbc", "q2_vs_warp_dxbc", "q2_vs_model_dxbc", "q2_vs_particle_dxbc" },
      { "q2_vs_dxil", "q2_ps_dxil", "q2_ps_motion_dxil", "q2_vs_warp_dxil", "q2_vs_model_dxil", "q2_vs_particle_dxil" },
      { "q2_vs_warp_d3d9", "q2_vs_model_d3d9", "q2_vs_particle_d3d9", "q2_ps_particle_d3d9", NULL, NULL }
   };
   blob blobs[SHADERS];
   int check, dumping, fails = 0, k;
   if (argc != 3 || (strcmp(argv[1], "update") && strcmp(argv[1], "check") && strcmp(argv[1], "dump")))
   {
      fprintf(stderr, "usage: shadergen update|check|dump DIR\n");
      return 2;
   }
   check = !strcmp(argv[1], "check");
   dumping = !strcmp(argv[1], "dump");

   for (k = 0; k < SHADERS; k++)
   {
      uint32_t *at = words + k * SLOT / 4;
      blobs[k].name = names[0][k];
      blobs[k].data = at;
      blobs[k].count = k == 0 ? spirv_vertex(at) : k < 3 ? spirv_fragment(at, k - 1) : spirv_vertex_kind(at, k - 2);
   }
   fails += include(argv[2], "q2_spv.inc", "The Vulkan renderer's shaders as SPIR-V 1.0", "spirv_gen.c", ".spv",
         blobs, SHADERS, 1, check, dumping);
   for (k = 0; k < SHADERS; k++)
   {
      unsigned char *at = bytes + k * SLOT;
      blobs[k].name = names[1][k];
      blobs[k].data = at;
      blobs[k].count = k == 0 ? dxbc_vertex(at) : k < 3 ? dxbc_pixel(at, k - 1) : dxbc_vertex_kind(at, k - 2);
   }
   fails += include(argv[2], "q2_dxbc.inc", "The Direct3D 11 and 12 renderers' shaders as DXBC, shader model 4.0", "dxbc_gen.c", ".dxbc",
         blobs, SHADERS, 0, check, dumping);
   for (k = 0; k < SHADERS; k++)
   {
      unsigned char *at = bytes + k * SLOT;
      blobs[k].name = names[2][k];
      blobs[k].data = at;
      blobs[k].count = k == 0 ? dxil_vertex(at) : k < 3 ? dxil_pixel(at, k - 1) : dxil_vertex_kind(at, k - 2);
   }
   fails += include(argv[2], "q2_dxil.inc", "The Direct3D 12 renderer's shaders as DXIL, shader model 6.0", "dxil_gen.c", ".dxil",
         blobs, SHADERS, 0, check, dumping);
   for (k = 0; k < 4; k++)
   {
      uint32_t *at = words + k * SLOT / 4;
      blobs[k].name = names[3][k];
      blobs[k].data = at;
      blobs[k].count = k < 3 ? d3d9_vertex_kind(at, k + 1) : d3d9_pixel(at);
   }
   fails += include(argv[2], "q2_d3d9.inc", "The Direct3D 9 renderer's shaders, shader models 2.0 and 3.0", "d3d9_gen.c", ".d3dbc",
         blobs, 4, 1, check, dumping);
   fails += include_air(argv[2], check, dumping);
   return fails ? 1 : 0;
}
