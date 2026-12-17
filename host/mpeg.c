/* sceMpeg adapter for a single PSP program stream. The game chooses the
 * source and supplies sectors by running its own ring-buffer callback. */
#include "host.h"
#include "hle_table.h"
#include "psmf.h"
#include <string.h>

enum {
  INVALID = 0x806101feu, OUT_OF_MEMORY = 0x80610022u,
  NO_DATA = 0x80618001u, NO_PLAYER = 0x80618002u,
  WORK_SIZE = 0x10000, RING_BYTES = 44, RING_OVERHEAD = 104
};

typedef struct {
  Movie* decoder;
  uint32_t ring, stride, format;
  uint32_t received, expected, tracks, video_frames, audio_frames;
  int finished;
} Player;

static Player player;

static int address_ok(uint32_t addr, size_t n) {
  addr &= NIMBUS_PSP_ADDR_MASK;
  return (addr >= 0x08000000 && addr < 0x0a000000 && n <= 0x0a000000-addr) ||
         (addr >= 0x04000000 && addr < 0x04200000 && n <= 0x04200000-addr);
}

void movie_shutdown(HostMachine* m) {
  if (player.decoder) {
    machine_log(m,"[movie] sectors=%u pictures=%u sound_packets=%u\n",
                player.received,player.video_frames,player.audio_frames);
    movie_close(player.decoder);
  }
  player = (Player){0};
}

static uint32_t stream_info(HostMachine* m, uint32_t header, uint32_t out, int get_size) {
  if (!address_ok(out,4)) return INVALID;
  wr32(m,out,0);
  if (!address_ok(header,16) || memcmp(gptr(m,header),"PSMF",4)) return INVALID;
  uint32_t offset = __builtin_bswap32(rd32(m,header+8));
  uint32_t size = __builtin_bswap32(rd32(m,header+12));
  if (offset < MOVIE_PACKET || !size || ((offset|size) & (MOVIE_PACKET-1))) return INVALID;
  player.expected = size / MOVIE_PACKET;
  wr32(m,out,get_size ? size : offset);
  return 0;
}

static void update_ring(HostMachine* m) {
  uint32_t released = movie_released(player.decoder,player.tracks);
  wr32(m,player.ring+4,released);
  wr32(m,player.ring+8,player.received);
  wr32(m,player.ring+12,player.received-released);
}

static uint32_t free_sectors(HostMachine* m, uint32_t ring) {
  if (!address_ok(ring,RING_BYTES)) return 0;
  uint32_t capacity = rd32(m,ring), busy = rd32(m,ring+12);
  return busy > capacity ? 0 : capacity - busy;
}

static uint32_t put(HostMachine* m, NimbusPspCtx* c, uint32_t ring, uint32_t request, uint32_t available) {
  if (!player.decoder || !ring || ring != player.ring || !address_ok(ring,RING_BYTES)) return INVALID;
  if (player.finished || !request || !available) return 0;
  uint32_t callback = rd32(m,ring+24), capacity = rd32(m,ring), buffer = rd32(m,ring+20);
  if (!capacity || capacity > 16384 || !address_ok(callback,4) ||
      !address_ok(buffer,(size_t)capacity*MOVIE_PACKET)) return INVALID;
  uint32_t free = free_sectors(m,ring);
  if (request > available) request = available;
  if (request > free) request = free;
  uint32_t total = 0;
  while (total < request && !player.finished && !m->stop) {
    uint32_t index = player.received % capacity;
    uint32_t n = capacity-index;
    if (n > request-total) n = request-total;
    if (player.expected && player.received < player.expected && n > player.expected-player.received)
      n = player.expected-player.received;
    uint32_t dst = buffer + index*MOVIE_PACKET;
    hle_run_guest_nested(c,callback,NIMBUS_PSP_PC_CALLBACK_RETURN,dst,n,rd32(m,ring+28),0);
    int got = (int32_t)c->r[2];
    if (m->stop || got < 0) return total ? total : (uint32_t)got;
    if ((uint32_t)got > n) return INVALID;
    for (int i = 0; i < got; ++i) {
      if (!movie_push(player.decoder,gptr(m,dst+i*MOVIE_PACKET))) {
        machine_log(m,"[movie] invalid packet %u\n",player.received);
        return INVALID;
      }
      ++player.received;
    }
    total += (uint32_t)got;
    if (!got || (player.expected && player.received == player.expected)) {
      if (!movie_finish(player.decoder)) return INVALID;
      player.finished = 1;
    }
    update_ring(m);
    if ((uint32_t)got < n) break;
  }
  return total;
}

static uint32_t next_unit(HostMachine* m, int id, uint32_t stream, uint32_t dst, uint32_t attr) {
  if (!player.decoder) return NO_PLAYER;
  if (!address_ok(dst,24) || (attr && !address_ok(attr,4)) ||
      stream != (uint32_t)(id+1) || !(player.tracks & (1u<<id))) return INVALID;
  MovieUnit unit;
  if (!movie_next(player.decoder,id,&unit)) return NO_DATA;
  wr32(m,dst,(uint32_t)(unit.pts>>32));
  wr32(m,dst+4,(uint32_t)unit.pts);
  wr32(m,dst+8,(uint32_t)(unit.dts>>32));
  wr32(m,dst+12,(uint32_t)unit.dts);
  wr32(m,dst+16,unit.serial);
  wr32(m,dst+20,unit.size);
  if (attr) wr32(m,attr,id == MOVIE_AVC);
  update_ring(m);
  return 0;
}

static uint32_t picture(HostMachine* m, uint32_t serial, uint32_t stride, uint32_t dst_ptr, uint32_t got) {
  if (!player.decoder) return NO_PLAYER;
  if (!address_ok(dst_ptr,4) || (got && !address_ok(got,4))) return INVALID;
  if (got) wr32(m,got,0);
  if (!stride) stride = player.stride;
  uint32_t dst = rd32(m,dst_ptr);
  size_t n = (size_t)stride*272*(player.format == 3 ? 4 : 2);
  if (!address_ok(dst,n)) return INVALID;
  int status = movie_video(player.decoder,serial,gptr(m,dst),n,stride,player.format);
  if (status<0) return INVALID;
  if (status) ++player.video_frames;
  if (got) wr32(m,got,(uint32_t)status);
  return 0;
}

uint32_t movie_call(HostMachine* m, NimbusPspCtx* c, int id) {
  const uint32_t a = c->r[4], b = c->r[5], d = c->r[6], e = c->r[7];
  const uint32_t arg4 = c->r[8], arg5 = c->r[9];
  switch (id) {
    case H_sceMpegInit: return 0;
    case H_sceMpegFinish:
    case H_sceMpegDelete: movie_shutdown(m); return 0;
    case H_sceMpegQueryMemSize: return WORK_SIZE;
    case H_sceMpegQueryStreamSize: return stream_info(m,a,b,1);
    case H_sceMpegQueryStreamOffset: return stream_info(m,b,d,0);
    case H_sceMpegRingbufferQueryMemSize:
      return a <= 16384 ? a * (MOVIE_PACKET+RING_OVERHEAD) : INVALID;
    case H_sceMpegRingbufferConstruct:
      if (!address_ok(a,RING_BYTES) || !b || b > 16384 || e < b*MOVIE_PACKET ||
          !address_ok(d,b*MOVIE_PACKET)) return INVALID;
      memset(gptr(m,a),0,RING_BYTES);
      wr32(m,a,b);
      wr32(m,a+16,MOVIE_PACKET);
      wr32(m,a+20,d);
      wr32(m,a+24,arg4);
      wr32(m,a+28,arg5);
      wr32(m,a+32,d+b*MOVIE_PACKET);
      return 0;
    case H_sceMpegRingbufferDestruct:
      if (a == player.ring) movie_shutdown(m);
      return 0;
    case H_sceMpegRingbufferAvailableSize: return free_sectors(m,a);
    case H_sceMpegRingbufferPut: return put(m,c,a,b,d);
    case H_sceMpegCreate: {
      if (!address_ok(a,4) || !address_ok(e,RING_BYTES) || !address_ok(b,WORK_SIZE)) return INVALID;
      if (d < WORK_SIZE) return OUT_OF_MEMORY;
      if (player.decoder) movie_shutdown(m);
      player.decoder = movie_open();
      if (!player.decoder) return OUT_OF_MEMORY;
      player.ring = e;
      player.stride = arg4 ? arg4 : 512;
      player.format = 3;
      wr32(m,a,b+48);
      wr32(m,e+40,a);
      machine_log(m,"[movie] created player, stride=%u ring=%u\n",player.stride,rd32(m,e));
      return 0;
    }
    case H_sceMpegRegistStream:
      if (!player.decoder || b>1 || d) return INVALID;
      player.tracks |= 1u<<b;
      return b+1;
    case H_sceMpegUnRegistStream:
      if (b==1 || b==2) player.tracks &= ~(1u<<(b-1));
      if (player.decoder) update_ring(m);
      return 0;
    case H_sceMpegFlushAllStream:
      if (!player.decoder) return NO_PLAYER;
      movie_close(player.decoder);
      player.decoder = movie_open();
      if (!player.decoder) return OUT_OF_MEMORY;
      player.received = player.finished = 0;
      update_ring(m);
      return 0;
    case H_sceMpegMallocAvcEsBuf: return player.decoder ? 1 : 0;
    case H_sceMpegFreeAvcEsBuf: return 0;
    case H_sceMpegQueryAtracEsSize:
      if (!address_ok(b,4) || !address_ok(d,4)) return INVALID;
      wr32(m,b,2112);
      wr32(m,d,8192);
      return 0;
    case H_sceMpegInitAu:
      if (!address_ok(d,24)) return INVALID;
      memset(gptr(m,d),0xff,16);
      wr32(m,d+16,b);
      wr32(m,d+20,0);
      return 0;
    case H_sceMpegGetAvcAu: return next_unit(m,MOVIE_AVC,b,d,e);
    case H_sceMpegGetAtracAu: return next_unit(m,MOVIE_ATRAC,b,d,e);
    case H_sceMpegAvcDecodeMode:
      if (!address_ok(b,8) || rd32(m,b)!=UINT32_MAX || rd32(m,b+4)>3) return INVALID;
      player.format = rd32(m,b+4);
      return 0;
    case H_sceMpegAvcDecode:
      if (!address_ok(b,24)) return INVALID;
      return picture(m,rd32(m,b+16),d,e,arg4);
    case H_sceMpegAvcDecodeStop:
      return picture(m,0,b,d,e);
    case H_sceMpegAtracDecode: {
      if (!player.decoder) return NO_PLAYER;
      if (!address_ok(b,24) || !address_ok(d,8192) || (d&1) || (e > 1 && !address_ok(e,4))) return INVALID;
      if (movie_sound(player.decoder,rd32(m,b+16),(int16_t*)gptr(m,d))!=2048) return INVALID;
      if (e > 1) wr32(m,e,1);
      ++player.audio_frames;
      return 0;
    }
    default: return INVALID;
  }
}
