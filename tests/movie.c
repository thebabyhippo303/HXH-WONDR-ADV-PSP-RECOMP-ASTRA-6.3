/* Verify the local disc movie. No media or decoded frames are written to disk. */
#define _FILE_OFFSET_BITS 64
#include "psmf.h"
#include <inttypes.h>
#include <libavutil/mem.h>
#include <libavutil/sha.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REQUIRE(ok) do { if (!(ok)) { fprintf(stderr, "movie check failed on line %d: %s\n",__LINE__,#ok); return 1; } } while(0)

static uint8_t pixels[272 * 512 * 4];
static unsigned frames, sounds, peak[2];
static struct AVSHA* sha;

static int decode(Movie* m, int final) {
  MovieUnit u;
  while (movie_next(m,MOVIE_ATRAC,&u)) {
    int16_t pcm[4096];
    REQUIRE(u.size==1128 && movie_sound(m,u.serial,pcm)==2048);
    for (int i=0; i<4096; i++) {
      unsigned value = (unsigned)abs(pcm[i]);
      if (peak[i%2] < value) peak[i%2] = value;
    }
    ++sounds;
  }
  for (;;) {
    int available = movie_next(m,MOVIE_AVC,&u);
    if (!available && !final) break;
    const int rc = movie_video(m, available ? u.serial : 0, pixels, sizeof pixels, 512, 3);
    REQUIRE(rc >= 0);
    if (!rc && !available) break;
    if (rc) {
      for (int y=0; y<272; y++) {
        const uint8_t* row = pixels+y*512*4;
        av_sha_update(sha,row,480*4);
        REQUIRE(row[480*4] == 0x5a && row[512*4-1] == 0x5a);
      }
      ++frames;
    }
  }
  return 0;
}

int main(int argc, char** argv) {
  REQUIRE(argc==4);
  FILE* iso = fopen(argv[1],"rb");
  REQUIRE(iso && fseeko(iso,(off_t)strtoull(argv[2],NULL,10),SEEK_SET)==0);
  uint32_t count = (uint32_t)strtoul(argv[3],NULL,10);
  Movie* m = movie_open();
  sha = av_sha_alloc();
  REQUIRE(m && sha && !av_sha_init(sha,256));
  uint8_t packet[MOVIE_PACKET] = {0};
  REQUIRE(!movie_push(m,packet));
  memset(pixels,0x5a,sizeof pixels);
  for (uint32_t i = 0; i < count; ++i) {
    REQUIRE(fread(packet,1,sizeof packet,iso)==sizeof packet);
    REQUIRE(movie_push(m,packet));
    REQUIRE(decode(m,0)==0);
    REQUIRE(movie_released(m,3)==i+1);
  }
  REQUIRE(movie_finish(m) && !decode(m,1));
  fclose(iso);
  uint8_t digest[32];
  av_sha_final(sha,digest);
  av_free(sha);
  movie_close(m);
  printf("sectors=%u frames=%u audio_packets=%u stereo_peaks=%u,%u\n",count,frames,sounds,peak[0],peak[1]);
  printf("RGBA SHA256=");
  for (int i=0; i<32; ++i) printf("%02x",digest[i]);
  puts("");
  REQUIRE(frames==4196 && sounds==3017 && peak[0] && peak[1]);
  return 0;
}
