#ifndef SHADERGEN_H
#define SHADERGEN_H
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Each writes one shader and returns its size: words for SPIR-V, bytes
 * for the Direct3D containers. */
unsigned spirv_vertex(uint32_t *out);
/* @motion: with the second target, the motion vectors */
unsigned spirv_fragment(uint32_t *out, int motion);
unsigned dxbc_vertex(unsigned char *out);
unsigned dxbc_pixel(unsigned char *out, int motion);
unsigned dxil_vertex(unsigned char *out);
unsigned dxil_pixel(unsigned char *out, int motion);
/* the vertex shaders of vertex_ir.h, by kind */
unsigned spirv_vertex_kind(uint32_t *out, int kind);
unsigned dxbc_vertex_kind(unsigned char *out, int kind);
unsigned dxil_vertex_kind(unsigned char *out, int kind);
/* Direct3D 9's, and the pixel shader of the particles */
unsigned d3d9_vertex_kind(uint32_t *out, int kind);
unsigned d3d9_pixel(uint32_t *out);

/* Metal's: a library (.metallib) of one function, as AIR, for iOS and tvOS
 * (@ios) or for macOS. @out needs room for the library and 1024 bytes.
 * @kind: vertex_ir.h's, VERTEX_BASE the one of a frame's own vertices */
unsigned air_vertex_kind(unsigned char *out, int kind, int ios);
unsigned air_fragment(unsigned char *out, int ios);

/* The checksum Direct3D keeps in a container's header, over what follows
 * it: MD5 with its own padding. */
void dxbc_checksum(const unsigned char *data, unsigned size, unsigned char *digest);

#endif
