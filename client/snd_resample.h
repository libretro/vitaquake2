/*
 * The sound system's signal path, free of the engine: the resampling
 * kernel, the streams that music and cinematics come in by, and the last
 * step to the samples the frontend takes.
 *
 * Everything is mixed into one accumulator of ints, a stereo pair a
 * frame, in which a 16-bit sample at full volume is the sample << 10
 * (S_ACC_SHIFT): a voice's gain is one part in 1024, a sample times it
 * is what the accumulator holds, and sixty-four at full scale fit. Nothing here allocates or copies a buffer on: sources
 * are read where they lie and the output is written where the caller
 * says.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#ifndef SND_RESAMPLE_H
#define SND_RESAMPLE_H

#define S_ACC_SHIFT 10

/* --- samples loaded whole (sound effects) --- */

/* How many samples @inlength at @inrate are at @outrate */
int S_ResampleLength(int inlength, int inrate, int outrate);

/* @in: @inlength mono samples, 8-bit unsigned or 16-bit little-endian
 * (@inwidth 1 or 2), wherever they lie; @out: S_ResampleLength of them as
 * 16-bit. Integer throughout: the same samples on every machine. */
void S_ResampleMono(short *out, const unsigned char *in, int inlength, int inwidth, int inrate, int outrate);

/* the IMA's ADPCM, four bits a sample and the high ones first, to 16-bit
 * samples with the low byte first (as a .wav has them) */
typedef struct { int value, at; } s_adpcm_t;	/* (all 0 as it begins) */
/* (@samples from the @first on, each @apart from the one before) */
void	S_AdpcmDecode (s_adpcm_t *st, short *out, int apart, const unsigned char *in, int first, int samples);
void	S_AdpcmSamples (unsigned char *out, const unsigned char *in, int samples);

/* --- streams (music, cinematics) --- */

/* Stereo pairs at the stream's own rate, written by whoever feeds it
 * straight into S_StreamSpace and resampled out of it into the
 * accumulator. The feeder owns the memory. */
typedef struct s_stream
{
   short *buf;       /* @cap pairs */
   int cap;
   int fill;         /* pairs in it, the kernel's history among them */
   int at;           /* the pair the next frame out is centred on... */
   unsigned frac;    /* ...and how far past it, in 2^32ths */
   unsigned step;    /* 16.16: pairs a frame out, to tell which way it goes */
   unsigned step_whole, step_frac;   /* the same in whole pairs and 2^32ths:
                      * a track an hour long ends where it should */
   int reach;        /* pairs the kernel reads either side of that one: a
                      * stream that ends is followed by as many of silence */
   int gain;         /* what the last frame painted went out at */
} s_stream_t;

/* Empty, at @inrate, for output at @outrate */
void S_StreamReset(s_stream_t *st, short *buf, int cap, int inrate, int outrate);
/* How many more pairs @frames of output take */
int S_StreamNeed(const s_stream_t *st, int frames);
/* Room for @pairs more (what has been played is let go of to make it);
 * NULL when even then there is none. Written, they are S_StreamAdd-ed. */
short *S_StreamSpace(s_stream_t *st, int pairs);
void S_StreamAdd(s_stream_t *st, int pairs);
/* The frames it has in it that are still to come out */
int S_StreamLeft(const s_stream_t *st);
/* Adds up to @frames to @acc, the gain going from the last call's to
 * @gain (256: as it is) over them; returns how many it had. */
int S_StreamPaint(s_stream_t *st, int *acc, int frames, int gain);

/* --- out --- */

/* The limiter: when what is mixed goes over the clipper's knee the whole
 * mix is turned down, quickly, so that the peak comes out at the knee,
 * and let up again over S_LIMIT_RELEASE_MS once it is quieter - loud is
 * turned down, not flattened. A mix that stays under the knee is not
 * touched. @state: the gain it left off at (S_LIMIT_UNITY to begin
 * with). Returns whether it changed anything. */
#define S_LIMIT_UNITY      65536
#define S_LIMIT_ATTACK     32		/* frames a turn down is spread over */
#define S_LIMIT_RELEASE_MS 400
/* the noise that rounds what goes out starts over */
void S_DitherForget(void);

int S_Limit(int *acc, int frames, int rate, int *state);

/* @acc as the frontend takes it, @frames pairs; what is over full scale
 * is bent in to it rather than cut off. @from, @to: a gain over the
 * frames, 256 for none. */
void S_Output16(short *out, const int *acc, int frames, int from, int to);
void S_OutputFloat(float *out, const int *acc, int frames, int from, int to);

#endif
