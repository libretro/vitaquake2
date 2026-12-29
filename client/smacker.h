/* Smacker films (.smk): Heretic II's. The pictures of one are 8-bit, with
 * a palette that comes when it changes, and are made from the one before:
 * a frame is decoded in one go from its bytes into the caller's memory. */
#ifndef CLIENT_SMACKER_H
#define CLIENT_SMACKER_H

typedef struct smk smk_t;

typedef struct
{
	int		width, height;
	int		frames;
	int		frame_us;		/* how long one is shown */
	int		rate;			/* its sound, 0: it has none that is played */
	int		sample_bytes;	/* 1 (unsigned) or 2 (low byte first) */
	int		channels;
	int		sound_max;		/* the most bytes of it that come with one frame */
} smk_info_t;

/* Reads @len bytes into @buf, and says how many it was */
typedef int (*smk_read_t) (void *user, void *buf, int len);

/* A film of @length bytes, NULL for one that cannot be played. All it
 * needs is allocated here, by what is found to fit in @length. */
smk_t	*SMK_Open (smk_read_t read, void *user, int length, smk_info_t *info);
void	SMK_Close (smk_t *s);
/* The next frame into @pic (width * height bytes), from @before, the one
 * before it (NULL: there is none); false at the film's end, or where it is
 * cut short. @palette: 768 bytes, kept by the caller from frame to frame;
 * *@recoloured: whether they are others now. @sound: room for sound_max
 * bytes, or NULL; *@sound_bytes: what came. */
int		SMK_Frame (smk_t *s, const unsigned char *before, unsigned char *pic, unsigned char *palette,
				int *recoloured, unsigned char *sound, int *sound_bytes);

#endif
