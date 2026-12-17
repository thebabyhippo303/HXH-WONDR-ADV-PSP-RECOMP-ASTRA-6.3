/* Wonder Adventure uses 480x272 AVC at 30000/1001 and stereo ATRAC3plus.
 * The guest submits MPEG-PS sectors. Extract complete access units across
 * sector boundaries and let the system FFmpeg codecs handle compression. */
#include "psmf.h"
#include "atrac.h"
#include <libavcodec/avcodec.h>
#include <libavutil/intreadwrite.h>
#include <libswscale/swscale.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH = 480, HEIGHT = 272, SAMPLE_RATE = 44100 };
enum { MAX_UNIT = 2*1024*1024, QUEUE_LIMIT = 48*1024*1024 };

typedef struct Unit {
  struct Unit* next;
  MovieUnit info;
  uint32_t sector;
  uint8_t data[];
} Unit;

typedef struct Track {
  uint8_t* pending;
  size_t length, capacity, scanned;
  uint64_t pts_base, dts_base;
  uint32_t count;
  int clock_set;
  Unit *head, *tail, *in_flight;
} Track;

struct Movie {
  Track track[2];
  uint32_t sectors;
  size_t queued;
  int finished, draining;
  AVCodecContext* video;
  AVFrame* frame;
  AVPacket* packet;
  struct SwsContext* colors;
  uint8_t* scratch;
  AtracDecoder* audio;
};

Movie* movie_open(void) {
  return calloc(1,sizeof(Movie));
}

static void clear_units(Unit* u) {
  while (u) {
    Unit* old = u;
    u = u->next;
    free(old);
  }
}

void movie_close(Movie* m) {
  if (!m) return;
  for (int i = 0; i < 2; ++i) {
    clear_units(m->track[i].head);
    clear_units(m->track[i].in_flight);
    free(m->track[i].pending);
  }
  avcodec_free_context(&m->video);
  av_frame_free(&m->frame);
  av_packet_free(&m->packet);
  sws_freeContext(m->colors);
  atrac_decoder_free(m->audio);
  free(m->scratch);
  free(m);
}

static int emit(Movie* m, int id, size_t n) {
  Track* t = &m->track[id];
  if (!n || n > t->length || m->queued + n > QUEUE_LIMIT) return 0;
  Unit* u = malloc(sizeof(Unit) + n);
  if (!u) return 0;
  uint64_t ticks = id == MOVIE_AVC ? (uint64_t)t->count*3003 :
                   (uint64_t)t->count*2048*90000/SAMPLE_RATE;
  u->info = (MovieUnit){++t->count, (uint32_t)n, t->pts_base+ticks, t->dts_base+ticks};
  u->sector = m->sectors;
  u->next = NULL;
  memcpy(u->data, t->pending, n);
  if (t->tail) t->tail->next = u;
  else t->head = u;
  t->tail = u;
  m->queued += n;
  t->length -= n;
  memmove(t->pending, t->pending+n, t->length);
  t->scanned = 0;
  return 1;
}

static int append(Movie* m, int id, const uint8_t* src, size_t n) {
  Track* t = &m->track[id];
  size_t size = t->length + n;
  if (size > MAX_UNIT) return 0;
  if (size > t->capacity) {
    uint8_t* grown = realloc(t->pending, 2*size);
    if (!grown) return 0;
    t->pending = grown;
    t->capacity = 2*size;
  }
  if (n) memcpy(t->pending + t->length, src, n);
  t->length = size;
  if (id == MOVIE_AVC) {
    // Each access unit on this UMD begins with an Annex B AUD NAL.
    // Retain up to four trailing bytes for a split delimiter.
    size_t pos = t->scanned ? t->scanned : 1;
    while (pos+5 <= t->length) {
      if (!memcmp(t->pending+pos, "\0\0\0\1\x09", 5)) {
        if (!emit(m,id,pos)) return 0;
        pos = 1;
      } else {
        ++pos;
      }
    }
    t->scanned = pos;
  } else {
    while (t->length >= 8) {
      if (AV_RB16(t->pending) != 0x0fd0) return 0;
      const unsigned bytes = 16 + 8*(AV_RB16(t->pending+2) & 1023);
      if (t->length < bytes) break;
      if (!emit(m,id,bytes)) return 0;
    }
  }
  return 1;
}

static uint64_t timestamp(const uint8_t* p) {
  return ((uint64_t)(p[0]&14) << 29) | ((uint64_t)(AV_RB16(p+1)>>1) << 15) |
         (AV_RB16(p+3)>>1);
}

int movie_push(Movie* m, const uint8_t packet[MOVIE_PACKET]) {
  if (!m || !packet || m->finished || AV_RB32(packet) != 0x000001ba) return 0;
  ++m->sectors;
  size_t pos = 14 + (packet[13] & 7);
  while (pos+4 <= MOVIE_PACKET) {
    const uint8_t* p = packet + pos;
    if (AV_RB24(p) != 1) return 0;
    unsigned code = p[3];
    if (code == 0xb9) return movie_finish(m);
    if (pos+6 > MOVIE_PACKET) return 0;
    size_t len = 6 + AV_RB16(p+4);
    pos += len;
    if (pos > MOVIE_PACKET) return 0;
    if (code != 0xe0 && code != 0xbd) continue;
    if (len < 9 || 9u+p[8] > len) return 0;
    int id = code == 0xe0 ? MOVIE_AVC : MOVIE_ATRAC;
    Track* t = &m->track[id];
    if ((p[7] & 128) && !t->clock_set) {
      if (p[8] < 5) return 0;
      t->pts_base = timestamp(p+9);
      t->dts_base = (p[7] & 64) && p[8]>=10 ? timestamp(p+14) : t->pts_base;
      t->clock_set = 1;
    }
    size_t start = 9 + p[8];
    if (id == MOVIE_ATRAC) {
      if (len < start + 4) return 0;
      if (p[start] != 0) continue;
      start += 4; // Private stream 1, soundtrack zero.
    }
    if (!append(m,id,p+start,len-start)) return 0;
  }
  return 1;
}

int movie_finish(Movie* m) {
  if (!m) return 0;
  if (m->finished) return 1;
  if (m->track[MOVIE_ATRAC].length) return 0;
  size_t n = m->track[MOVIE_AVC].length;
  if (n && !emit(m,MOVIE_AVC,n)) return 0;
  m->finished = 1;
  return 1;
}

// Keep a packet until the guest decodes it, including interleaved audio and video.
int movie_next(Movie* m, unsigned id, MovieUnit* info) {
  if (!m || id>1 || !info) return 0;
  Track* t = &m->track[id];
  Unit* u = t->head;
  if (!u) return 0;
  if (!(t->head = u->next)) t->tail = NULL;
  u->next = t->in_flight;
  t->in_flight = u;
  *info = u->info;
  return 1;
}

static Unit* take(Movie* m, unsigned id, uint32_t serial) {
  Unit** it = &m->track[id].in_flight;
  while (*it && (*it)->info.serial != serial) it = &(*it)->next;
  if (!*it) return NULL;
  Unit* u = *it;
  *it = u->next;
  m->queued -= u->info.size;
  return u;
}

uint32_t movie_released(const Movie* m, unsigned track_mask) {
  if (!m) return 0;
  uint32_t count = m->sectors;
  for (int i=0;i<2;i++) {
    const Unit* first = m->track[i].head;
    if ((track_mask & (1u<<i)) && first && first->sector-1 < count) count = first->sector-1;
  }
  return count;
}

int movie_sound(Movie* m, uint32_t serial, int16_t pcm[4096]) {
  if (!m || !pcm) return -1;
  Unit* u = take(m,MOVIE_ATRAC,serial);
  if (!u) return -1;
  int bytes = (int)u->info.size - 8;
  if (!m->audio) m->audio = atrac_decoder_create(0x1000,2,SAMPLE_RATE,bytes);
  int samples = atrac_decoder_decode(m->audio,u->data+8,bytes,pcm,2,2048);
  free(u);
  return samples;
}

static int video_init(Movie* m) {
  const AVCodec* c = avcodec_find_decoder(AV_CODEC_ID_H264);
  if (!c) return 0;
  m->packet = av_packet_alloc();
  m->frame = av_frame_alloc();
  m->video = avcodec_alloc_context3(c);
  if (!m->packet || !m->frame || !m->video) return 0;
  m->video->thread_count = 1;
  m->video->max_pixels = WIDTH * 320;
  m->video->pkt_timebase = (AVRational){1,90000};
  return avcodec_open2(m->video,c,NULL)>=0;
}

static uint16_t pack_pixel(const uint8_t* p, unsigned format) {
  if (format == 0) return (p[0]>>3) | ((p[1]>>2)<<5) | ((p[2]>>3)<<11);
  if (format == 1) return (p[0]>>3) | ((p[1]>>3)<<5) | ((p[2]>>3)<<10) | 0x8000u;
  return (p[0]>>4) | ((p[1]>>4)<<4) | ((p[2]>>4)<<8) | 0xf000u;
}

int movie_video(Movie* m, uint32_t serial, uint8_t* pixels, size_t capacity,
                unsigned stride, unsigned format) {
  if (!m || !pixels || stride<WIDTH || stride>2048 || format>3) return -1;
  size_t bytes = (size_t)stride*HEIGHT*(format==3 ? 4 : 2);
  if (capacity<bytes || (m->draining && serial)) return -1;
  if (!m->video && !video_init(m)) return -1;
  if (!m->packet || !m->frame || !avcodec_is_open(m->video)) return -1;
  int rc;
  if (serial) {
    Unit* u = take(m,MOVIE_AVC,serial);
    if (!u) return -1;
    AVPacket* packet = m->packet;
    av_packet_unref(packet);
    rc = av_new_packet(packet, (int)u->info.size);
    if (rc>=0) {
      memcpy(packet->data,u->data,u->info.size);
      packet->pts = (int64_t)u->info.pts;
      packet->dts = (int64_t)u->info.dts;
      rc = avcodec_send_packet(m->video,packet);
    }
    free(u);
    if (rc<0) return -1;
  } else if (!m->draining) {
    rc = avcodec_send_packet(m->video,NULL);
    if (rc<0 && rc!=AVERROR_EOF) return -1;
    m->draining = 1;
  }
  AVFrame* f = m->frame;
  av_frame_unref(f);
  rc = avcodec_receive_frame(m->video,f);
  if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) return 0;
  if (rc<0 || f->width!=WIDTH || f->height!=HEIGHT) return -1;
  m->colors = sws_getCachedContext(m->colors,WIDTH,HEIGHT,f->format,WIDTH,HEIGHT,
                                   AV_PIX_FMT_RGBA,SWS_BICUBIC,NULL,NULL,NULL);
  if (!m->colors) return -1;
  if (format!=3 && !m->scratch) m->scratch = malloc(WIDTH*HEIGHT*4);
  uint8_t* dest[4] = {format==3 ? pixels : m->scratch, NULL, NULL, NULL};
  int pitch[4] = {format==3 ? (int)stride*4 : WIDTH*4, 0, 0, 0};
  if (!dest[0] || sws_scale(m->colors, (const uint8_t* const*)f->data, f->linesize,
                            0, HEIGHT, dest, pitch) != HEIGHT) return -1;
  if (format!=3) {
    for (unsigned y=0; y<HEIGHT; ++y)
      for (unsigned x=0; x<WIDTH; ++x) {
        uint16_t v = pack_pixel(m->scratch+4*(y*WIDTH+x),format);
        AV_WL16(pixels+2*(y*stride+x),v);
      }
  }
  return 1;
}
