/* Local PSP program-stream playback. The caller supplies 2 KiB sectors. */
#pragma once

#include <stddef.h>
#include <stdint.h>

enum { MOVIE_AVC = 0, MOVIE_ATRAC = 1, MOVIE_PACKET = 2048 };
typedef struct Movie Movie;
typedef struct MovieUnit {
  uint32_t serial, size;
  uint64_t pts, dts;
} MovieUnit;

Movie* movie_open(void);
void movie_close(Movie* movie);
int movie_push(Movie* movie, const uint8_t packet[MOVIE_PACKET]);
int movie_finish(Movie* movie);
int movie_next(Movie* movie, unsigned track, MovieUnit* unit);
uint32_t movie_released(const Movie* movie, unsigned track_mask);
int movie_video(Movie* movie, uint32_t serial, uint8_t* pixels, size_t capacity,
                unsigned stride, unsigned format);
int movie_sound(Movie* movie, uint32_t serial, int16_t pcm[4096]);
