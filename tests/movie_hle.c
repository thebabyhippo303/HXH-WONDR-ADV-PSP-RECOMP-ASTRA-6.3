/* Drive the movie calls with real file data and a small ring. The reader
 * replaces the guest callback here, so this test does not prove story playback. */
#define _FILE_OFFSET_BITS 64
#include "host.h"
#include "hle_table.h"
#include <libavutil/sha.h>
#include <libavutil/mem.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"movie ABI line %d: %s\n",__LINE__,#x); exit(1); } } while(0)
enum {
  HEADER = 0x08100000, RING = 0x08102000, STORE = 0x08110000,
  HANDLE = 0x08103000, INFO = HANDLE+16, AU = INFO+48, CB = 0x08800000,
  WORK = 0x08200000, PIXELS = 0x08300000, SAMPLES = 0x08400000, PACKETS = 17
};
static HostMachine machine;
static NimbusPspCtx regs;
static FILE* disc;
static unsigned callbacks, wraps;
static struct AVSHA* hash;

void machine_log(HostMachine* m, const char* format, ...) {
  (void)m;
  va_list args;
  va_start(args,format);
  vfprintf(stderr,format,args);
  va_end(args);
}

void hle_run_guest_nested(NimbusPspCtx* c, uint32_t entry, uint32_t sentinel,
                          uint32_t addr, uint32_t n, uint32_t arg, uint32_t unused) {
  CHECK(entry==CB && sentinel==NIMBUS_PSP_PC_CALLBACK_RETURN && arg==73 && !unused);
  CHECK(n>0 && n<=PACKETS && addr>=STORE && addr+2048*n<=STORE+2048*PACKETS);
  if (callbacks++ && addr==STORE) ++wraps;
  c->r[2] = (uint32_t)fread(gptr(&machine,addr),2048,n,disc);
}

static uint32_t invoke(int op, uint32_t a, uint32_t b, uint32_t c,
                       uint32_t d, uint32_t e, uint32_t f) {
  regs.r[4] = a; regs.r[5] = b; regs.r[6] = c;
  regs.r[7] = d; regs.r[8] = e; regs.r[9] = f;
  return movie_call(&machine,&regs,op);
}

static void picture(void) {
  for (int i=0; i<272; ++i) {
    uint8_t* src = gptr(&machine,PIXELS + i*512*4);
    CHECK(src[480*4] == 0x5a);
    av_sha_update(hash,src,480*4);
  }
}

int main(int argc, char** argv) {
  CHECK(argc==3);
  HostMachine* m = &machine;
  m->fastmem = calloc(1,0x0a000000u);
  CHECK(m->fastmem);
  hash = av_sha_alloc();
  CHECK(hash && av_sha_init(hash,256)==0);
  disc = fopen(argv[1],"rb");
  CHECK(disc && !fseeko(disc,(off_t)strtoull(argv[2],NULL,10),SEEK_SET));
  CHECK(fread(gptr(m,HEADER),1,2048,disc)==2048);
  CHECK(!invoke(H_sceMpegRingbufferConstruct,RING,PACKETS,STORE,PACKETS*2152,CB,73));
  CHECK(!invoke(H_sceMpegCreate,HANDLE,WORK,65536,RING,512,0));
  CHECK(!invoke(H_sceMpegQueryStreamSize,HEADER,INFO,0,0,0,0));
  CHECK(!invoke(H_sceMpegQueryStreamOffset,HANDLE,HEADER,INFO+4,0,0,0));
  CHECK(rd32(m,INFO+4)==2048 && rd32(m,INFO)/2048==13511);
  unsigned v = invoke(H_sceMpegRegistStream,HANDLE,0,0,0,0,0);
  unsigned a = invoke(H_sceMpegRegistStream,HANDLE,1,0,0,0,0);
  CHECK(a && v && a!=v);
  CHECK(!invoke(H_sceMpegInitAu,HANDLE,1,AU,0,0,0));
  wr32(m,INFO+8,PIXELS);
  memset(gptr(m,PIXELS),0x5a,512*272*4);
  unsigned sectors=0, frames=0, sounds=0;
  while (sectors<rd32(m,INFO)/2048) {
    unsigned n=invoke(H_sceMpegRingbufferAvailableSize,RING,0,0,0,0,0);
    CHECK(n==PACKETS);
    unsigned wrote=invoke(H_sceMpegRingbufferPut,RING,13,n,0,0,0);
    CHECK(wrote>0 && wrote<=13);
    sectors+=wrote;
    while (!invoke(H_sceMpegGetAtracAu,HANDLE,a,AU,0,0,0)) {
      CHECK(!invoke(H_sceMpegAtracDecode,HANDLE,AU,SAMPLES,INFO+20,0,0));
      CHECK(rd32(m,INFO+20)==1);
      ++sounds;
    }
    while (!invoke(H_sceMpegGetAvcAu,HANDLE,v,AU,0,0,0)) {
      CHECK(!invoke(H_sceMpegAvcDecode,HANDLE,AU,512,INFO+8,INFO+12,0));
      if (rd32(m,INFO+12)) { picture(); ++frames; }
    }
  }
  for (;;) {
    CHECK(!invoke(H_sceMpegAvcDecodeStop,HANDLE,512,INFO+8,INFO+12,0,0));
    if (!rd32(m,INFO+12)) break;
    picture();
    ++frames;
  }
  CHECK(sectors==13511 && frames==4196 && sounds==3017 && wraps>700);
  CHECK(!invoke(H_sceMpegDelete,HANDLE,0,0,0,0,0));
  uint8_t digest[32];
  av_sha_final(hash,digest);
  av_free(hash);
  printf("callbacks=%u wraps=%u frames=%u audio_packets=%u\nRGBA SHA256=",callbacks,wraps,frames,sounds);
  for (int i=0; i<32; ++i) printf("%02x",digest[i]);
  puts("");
  fclose(disc);
  free(m->fastmem);
  return 0;
}
