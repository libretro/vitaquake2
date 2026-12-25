/* r_aliasverts.h -- a model's vertices, from two of its poses to the
 * screen: in between, transformed, lit, projected and tested against the
 * edges of the view.
 *
 * Written for SSE2 and for NEON four at a time, and plainly: the plain one
 * is the reference, and SSE2 gives its numbers bit for bit
 * (tools/codectest/aliastest.c). Apart from the rest of the renderer for
 * that test. Included where finalvert_t, dtrivertx_t, byte and the
 * ALIAS_..._CLIP flags are known. */
#ifndef R_ALIASVERTS_H
#define R_ALIASVERTS_H

#if !defined(ALIASVERTS_PLAIN)
#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define ALIASVERTS_SSE2 1
#elif defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#define ALIASVERTS_NEON 1
#endif
#endif

typedef struct
{
	float		(*normals)[3];
	float		transform[3][4];		/* to the eye */
	float		move[3], back[3], front[3];	/* between the poses */
	float		shell;					/* out along the normal */
	float		light[3], shade;
	int			ambient;
	float		zclip, ziscale;
	float		xscale, yscale, xcenter, ycenter;
	int			left, top, right, bottom;
} aliasverts_t;

static void AliasVerts_Plain (const aliasverts_t *av, int count, finalvert_t *fv, const dtrivertx_t *oldv, const dtrivertx_t *newv)
{
	int		i;

	for ( ; count > 0 ; count--, fv++, oldv++, newv++)
	{
		const float	*normal = av->normals[newv->lightnormalindex];
		float		at[3], lightcos, zi;
		int			l = av->ambient;

		for (i = 0 ; i < 3 ; i++)
			at[i] = av->move[i] + oldv->v[i] * av->back[i] + newv->v[i] * av->front[i];
		if (av->shell)
			for (i = 0 ; i < 3 ; i++)
				at[i] += normal[i] * av->shell;
		for (i = 0 ; i < 3 ; i++)
			fv->xyz[i] = at[0] * av->transform[i][0] + at[1] * av->transform[i][1]
				+ at[2] * av->transform[i][2] + av->transform[i][3];

		/* (the least ambient and shading light there is keeps it from
		 * being too low, but not from being too bright) */
		lightcos = normal[0] * av->light[0] + normal[1] * av->light[1] + normal[2] * av->light[2];
		if (lightcos < 0)
		{
			l += (int)(av->shade * lightcos);
			if (l < 0)
				l = 0;
		}
		fv->l = l;

		if (fv->xyz[2] < av->zclip)
		{
			fv->flags = ALIAS_Z_CLIP;
			continue;
		}
		zi = 1.0f / fv->xyz[2];
		fv->zi = (int)(zi * av->ziscale);
		fv->u = (int)((fv->xyz[0] * av->xscale * zi) + av->xcenter);
		fv->v = (int)((fv->xyz[1] * av->yscale * zi) + av->ycenter);
		fv->flags = (fv->u < av->left ? ALIAS_LEFT_CLIP : 0) | (fv->v < av->top ? ALIAS_TOP_CLIP : 0)
			| (fv->u > av->right ? ALIAS_RIGHT_CLIP : 0) | (fv->v > av->bottom ? ALIAS_BOTTOM_CLIP : 0);
	}
}

#if defined(ALIASVERTS_SSE2)
#define AV_DOT(m, x, y, z) _mm_add_ps (_mm_add_ps (_mm_mul_ps (x, _mm_set1_ps ((m)[0])), \
	_mm_mul_ps (y, _mm_set1_ps ((m)[1]))), _mm_mul_ps (z, _mm_set1_ps ((m)[2])))
#define AV_LERP(i, a, b) _mm_add_ps (_mm_add_ps (_mm_set1_ps (av->move[i]), \
	_mm_mul_ps (a, _mm_set1_ps (av->back[i]))), _mm_mul_ps (b, _mm_set1_ps (av->front[i])))
#define AV_BYTE(raw, i) _mm_cvtepi32_ps (_mm_and_si128 (_mm_srli_epi32 (raw, (i) * 8), octet))

static void AliasVerts (const aliasverts_t *av, int count, finalvert_t *fv, const dtrivertx_t *oldv, const dtrivertx_t *newv)
{
	const __m128i	octet = _mm_set1_epi32 (255);
	int				k;

	for ( ; count >= 4 ; count -= 4, fv += 4, oldv += 4, newv += 4)
	{
		const __m128i	o = _mm_loadu_si128 ((const __m128i *)oldv);
		const __m128i	n = _mm_loadu_si128 ((const __m128i *)newv);
		const float		*n0 = av->normals[newv[0].lightnormalindex], *n1 = av->normals[newv[1].lightnormalindex];
		const float		*n2 = av->normals[newv[2].lightnormalindex], *n3 = av->normals[newv[3].lightnormalindex];
		const __m128	nx = _mm_setr_ps (n0[0], n1[0], n2[0], n3[0]);
		const __m128	ny = _mm_setr_ps (n0[1], n1[1], n2[1], n3[1]);
		const __m128	nz = _mm_setr_ps (n0[2], n1[2], n2[2], n3[2]);
		__m128			x = AV_LERP (0, AV_BYTE (o, 0), AV_BYTE (n, 0));
		__m128			y = AV_LERP (1, AV_BYTE (o, 1), AV_BYTE (n, 1));
		__m128			z = AV_LERP (2, AV_BYTE (o, 2), AV_BYTE (n, 2));
		__m128			tx, ty, tz, zi, lightcos;
		__m128i			iu, iv, izi, l, dark, flags, behind;
		int				u[4], v[4], d[4], light[4], f[4];
		float			ex[4], ey[4], ez[4];

		if (av->shell)
		{
			const __m128 shell = _mm_set1_ps (av->shell);

			x = _mm_add_ps (x, _mm_mul_ps (nx, shell));
			y = _mm_add_ps (y, _mm_mul_ps (ny, shell));
			z = _mm_add_ps (z, _mm_mul_ps (nz, shell));
		}
		tx = _mm_add_ps (AV_DOT (av->transform[0], x, y, z), _mm_set1_ps (av->transform[0][3]));
		ty = _mm_add_ps (AV_DOT (av->transform[1], x, y, z), _mm_set1_ps (av->transform[1][3]));
		tz = _mm_add_ps (AV_DOT (av->transform[2], x, y, z), _mm_set1_ps (av->transform[2][3]));

		lightcos = AV_DOT (av->light, nx, ny, nz);
		dark = _mm_castps_si128 (_mm_cmplt_ps (lightcos, _mm_setzero_ps ()));
		l = _mm_add_epi32 (_mm_set1_epi32 (av->ambient),
			_mm_and_si128 (dark, _mm_cvttps_epi32 (_mm_mul_ps (_mm_set1_ps (av->shade), lightcos))));
		l = _mm_andnot_si128 (_mm_and_si128 (dark, _mm_cmplt_epi32 (l, _mm_setzero_si128 ())), l);

		/* (behind the near plane there is nothing to project, and what it
		 * comes to is not kept) */
		behind = _mm_castps_si128 (_mm_cmplt_ps (tz, _mm_set1_ps (av->zclip)));
		zi = _mm_div_ps (_mm_set1_ps (1.0f), tz);
		izi = _mm_cvttps_epi32 (_mm_mul_ps (zi, _mm_set1_ps (av->ziscale)));
		iu = _mm_cvttps_epi32 (_mm_add_ps (_mm_mul_ps (_mm_mul_ps (tx, _mm_set1_ps (av->xscale)), zi), _mm_set1_ps (av->xcenter)));
		iv = _mm_cvttps_epi32 (_mm_add_ps (_mm_mul_ps (_mm_mul_ps (ty, _mm_set1_ps (av->yscale)), zi), _mm_set1_ps (av->ycenter)));
		flags = _mm_or_si128 (
			_mm_or_si128 (_mm_and_si128 (_mm_cmplt_epi32 (iu, _mm_set1_epi32 (av->left)), _mm_set1_epi32 (ALIAS_LEFT_CLIP)),
				_mm_and_si128 (_mm_cmplt_epi32 (iv, _mm_set1_epi32 (av->top)), _mm_set1_epi32 (ALIAS_TOP_CLIP))),
			_mm_or_si128 (_mm_and_si128 (_mm_cmpgt_epi32 (iu, _mm_set1_epi32 (av->right)), _mm_set1_epi32 (ALIAS_RIGHT_CLIP)),
				_mm_and_si128 (_mm_cmpgt_epi32 (iv, _mm_set1_epi32 (av->bottom)), _mm_set1_epi32 (ALIAS_BOTTOM_CLIP))));
		flags = _mm_or_si128 (_mm_andnot_si128 (behind, flags), _mm_and_si128 (behind, _mm_set1_epi32 (ALIAS_Z_CLIP)));

		_mm_storeu_si128 ((__m128i *)u, iu);
		_mm_storeu_si128 ((__m128i *)v, iv);
		_mm_storeu_si128 ((__m128i *)d, izi);
		_mm_storeu_si128 ((__m128i *)light, l);
		_mm_storeu_si128 ((__m128i *)f, flags);
		_mm_storeu_ps (ex, tx);
		_mm_storeu_ps (ey, ty);
		_mm_storeu_ps (ez, tz);
#elif defined(ALIASVERTS_NEON)
#define AV_DOT(m, x, y, z) vaddq_f32 (vaddq_f32 (vmulq_n_f32 (x, (m)[0]), vmulq_n_f32 (y, (m)[1])), vmulq_n_f32 (z, (m)[2]))
#define AV_LERP(i, a, b) vaddq_f32 (vaddq_f32 (vdupq_n_f32 (av->move[i]), \
	vmulq_n_f32 (a, av->back[i])), vmulq_n_f32 (b, av->front[i]))
#define AV_BYTE(raw, i) vcvtq_f32_u32 (vandq_u32 (vshlq_u32 (raw, vdupq_n_s32 (-(i) * 8)), octet))

static void AliasVerts (const aliasverts_t *av, int count, finalvert_t *fv, const dtrivertx_t *oldv, const dtrivertx_t *newv)
{
	const uint32x4_t	octet = vdupq_n_u32 (255);
	int					k;

	for ( ; count >= 4 ; count -= 4, fv += 4, oldv += 4, newv += 4)
	{
		const uint32x4_t	o = vreinterpretq_u32_u8 (vld1q_u8 ((const uint8_t *)oldv));
		const uint32x4_t	n = vreinterpretq_u32_u8 (vld1q_u8 ((const uint8_t *)newv));
		const float			*nn[4];
		float32x4_t			nx, ny, nz, x, y, z, tx, ty, tz, zi, lightcos;
		int32x4_t			iu, iv, izi, l;
		uint32x4_t			dark, flags, behind;
		int32_t				u[4], v[4], d[4], light[4];
		uint32_t			f[4];
		float				ex[4], ey[4], ez[4];

		for (k = 0 ; k < 4 ; k++)
		{
			nn[k] = av->normals[newv[k].lightnormalindex];
			ex[k] = nn[k][0];
			ey[k] = nn[k][1];
			ez[k] = nn[k][2];
		}
		nx = vld1q_f32 (ex);
		ny = vld1q_f32 (ey);
		nz = vld1q_f32 (ez);
		x = AV_LERP (0, AV_BYTE (o, 0), AV_BYTE (n, 0));
		y = AV_LERP (1, AV_BYTE (o, 1), AV_BYTE (n, 1));
		z = AV_LERP (2, AV_BYTE (o, 2), AV_BYTE (n, 2));
		if (av->shell)
		{
			x = vaddq_f32 (x, vmulq_n_f32 (nx, av->shell));
			y = vaddq_f32 (y, vmulq_n_f32 (ny, av->shell));
			z = vaddq_f32 (z, vmulq_n_f32 (nz, av->shell));
		}
		tx = vaddq_f32 (AV_DOT (av->transform[0], x, y, z), vdupq_n_f32 (av->transform[0][3]));
		ty = vaddq_f32 (AV_DOT (av->transform[1], x, y, z), vdupq_n_f32 (av->transform[1][3]));
		tz = vaddq_f32 (AV_DOT (av->transform[2], x, y, z), vdupq_n_f32 (av->transform[2][3]));

		lightcos = AV_DOT (av->light, nx, ny, nz);
		dark = vcltq_f32 (lightcos, vdupq_n_f32 (0.0f));
		l = vaddq_s32 (vdupq_n_s32 (av->ambient), vandq_s32 (vreinterpretq_s32_u32 (dark),
			vcvtq_s32_f32 (vmulq_n_f32 (lightcos, av->shade))));
		l = vbslq_s32 (dark, vmaxq_s32 (l, vdupq_n_s32 (0)), l);

		behind = vcltq_f32 (tz, vdupq_n_f32 (av->zclip));
		zi = vdivq_f32 (vdupq_n_f32 (1.0f), tz);
		izi = vcvtq_s32_f32 (vmulq_n_f32 (zi, av->ziscale));
		iu = vcvtq_s32_f32 (vaddq_f32 (vmulq_f32 (vmulq_n_f32 (tx, av->xscale), zi), vdupq_n_f32 (av->xcenter)));
		iv = vcvtq_s32_f32 (vaddq_f32 (vmulq_f32 (vmulq_n_f32 (ty, av->yscale), zi), vdupq_n_f32 (av->ycenter)));
		flags = vorrq_u32 (
			vorrq_u32 (vandq_u32 (vcltq_s32 (iu, vdupq_n_s32 (av->left)), vdupq_n_u32 (ALIAS_LEFT_CLIP)),
				vandq_u32 (vcltq_s32 (iv, vdupq_n_s32 (av->top)), vdupq_n_u32 (ALIAS_TOP_CLIP))),
			vorrq_u32 (vandq_u32 (vcgtq_s32 (iu, vdupq_n_s32 (av->right)), vdupq_n_u32 (ALIAS_RIGHT_CLIP)),
				vandq_u32 (vcgtq_s32 (iv, vdupq_n_s32 (av->bottom)), vdupq_n_u32 (ALIAS_BOTTOM_CLIP))));
		flags = vbslq_u32 (behind, vdupq_n_u32 (ALIAS_Z_CLIP), flags);

		vst1q_s32 (u, iu);
		vst1q_s32 (v, iv);
		vst1q_s32 (d, izi);
		vst1q_s32 (light, l);
		vst1q_u32 (f, flags);
		vst1q_f32 (ex, tx);
		vst1q_f32 (ey, ty);
		vst1q_f32 (ez, tz);
#endif
#if defined(ALIASVERTS_SSE2) || defined(ALIASVERTS_NEON)
		for (k = 0 ; k < 4 ; k++)
		{
			fv[k].l = light[k];
			fv[k].flags = (int)f[k];
			fv[k].xyz[0] = ex[k];
			fv[k].xyz[1] = ey[k];
			fv[k].xyz[2] = ez[k];
			fv[k].u = u[k];
			fv[k].v = v[k];
			fv[k].zi = d[k];
		}
	}
	AliasVerts_Plain (av, count, fv, oldv, newv);
}
#undef AV_DOT
#undef AV_LERP
#undef AV_BYTE
#else
#define AliasVerts AliasVerts_Plain
#endif

#endif /* R_ALIASVERTS_H */
