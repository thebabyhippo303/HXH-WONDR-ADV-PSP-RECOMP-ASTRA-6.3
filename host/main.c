#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <iconv.h>
#include "host.h"
#include "audio.h"

static uint32_t button_mask(const char* s) {
  uint32_t m = 0;
  char buf[256]; strncpy(buf, s, sizeof buf - 1); buf[sizeof buf - 1] = 0;
  char* sv2 = NULL; for (char* tok = strtok_r(buf, "+|, ", &sv2); tok; tok = strtok_r(NULL, "+|, ", &sv2)) {
    if (!strcasecmp(tok, "CROSS")) m |= 0x4000;
    else if (!strcasecmp(tok, "CIRCLE")) m |= 0x2000;
    else if (!strcasecmp(tok, "SQUARE")) m |= 0x8000;
    else if (!strcasecmp(tok, "TRIANGLE")) m |= 0x1000;
    else if (!strcasecmp(tok, "START")) m |= 0x8;
    else if (!strcasecmp(tok, "SELECT")) m |= 0x1;
    else if (!strcasecmp(tok, "UP")) m |= 0x10;
    else if (!strcasecmp(tok, "RIGHT")) m |= 0x20;
    else if (!strcasecmp(tok, "DOWN")) m |= 0x40;
    else if (!strcasecmp(tok, "LEFT")) m |= 0x80;
    else if (!strcasecmp(tok, "NORTH")) m |= 1u<<16;
    else if (!strcasecmp(tok, "EAST")) m |= 1u<<17;
    else if (!strcasecmp(tok, "SOUTH")) m |= 1u<<18;
    else if (!strcasecmp(tok, "WEST")) m |= 1u<<19;
    else if (!strcasecmp(tok, "L")) m |= 0x100;
    else if (!strcasecmp(tok, "R")) m |= 0x200;
  }
  return m;
}

static void parse_route(HostMachine* m, const char* spec) {
  char buf[4096]; strncpy(buf, spec, sizeof buf - 1); buf[sizeof buf - 1] = 0;
  char* sv = NULL; for (char* item = strtok_r(buf, ";", &sv); item; item = strtok_r(NULL, ";", &sv)) {
    while (*item == ' ') item++;
    char* colon = strchr(item, ':');
    if (!colon) continue;
    *colon = 0;
    unsigned long long a = 0, b = 0;
    if (sscanf(item, "%llu-%llu", &a, &b) != 2) { b = a = strtoull(item, NULL, 10); }
    if (m->route_n < 128) {
      m->route[m->route_n].start = a; m->route[m->route_n].end = b;
      m->route[m->route_n].mask = button_mask(colon + 1);
      m->route_n++;
    }
  }
}

static int parse_nickname(HostMachine* m, const char* text) {
  iconv_t converter = iconv_open("UTF-16LE", "UTF-8");
  if (converter == (iconv_t)-1) return 0;
  size_t left = strlen(text), remaining = sizeof(m->nickname) - 2;
  char* in = (char*)text;
  char* out = (char*)m->nickname;
  size_t rc = iconv(converter, &in, &left, &out, &remaining);
  iconv_close(converter);
  if (rc == (size_t)-1 || left || !m->nickname[0]) return 0;
  for (int i = 0; i < 8 && m->nickname[i]; ++i)
    if (m->nickname[i] < 32 || m->nickname[i] == 127) return 0;
  return 1;
}

int main(int argc, char** argv) {
  static HostMachine M;
  HostMachine* m = &M;
  const char* elf_path = NULL;
  const char* iso_path = NULL;
  const char* memstick = "memstick";
  const char* log_path = "host.log";
  const char* route = NULL;
  const char* nickname = "Nimbus";
  machine_init(m);

  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--elf") && i + 1 < argc) elf_path = argv[++i];
    else if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso_path = argv[++i];
    else if (!strcmp(argv[i], "--memstick") && i + 1 < argc) memstick = argv[++i];
    else if (!strcmp(argv[i], "--log") && i + 1 < argc) log_path = argv[++i];
    else if (!strcmp(argv[i], "--headless")) m->headless = 1;
    else if (!strcmp(argv[i], "--fast-until") && i+1 < argc) m->fast_until = strtoull(argv[++i], NULL, 10);
    else if (!strcmp(argv[i], "--stats-from") && i+1 < argc) m->stats_from = strtoull(argv[++i], NULL, 10);
    else if (!strcmp(argv[i], "--pace")) m->pace_headless = 1;
    else if (!strcmp(argv[i], "--force-refresh")) m->force_refresh = 1;
    else if (!strcmp(argv[i], "--scale-at") && i+1 < argc) {
      unsigned long long field;
      int scale;
      char tail;
      if (m->scale_count >= 32 || sscanf(argv[++i], "%llu:%d%c", &field, &scale, &tail) != 2 ||
          !field || scale < 1 || scale > 8 || scale == 5 || scale == 7) {
        fprintf(stderr, "Use --scale-at FIELD:SCALE with 1,2,3,4,6,8\n");
        return 2;
      }
      m->scales[m->scale_count++] = (struct ScaleEvent){field, scale};
    }
    else if (!strcmp(argv[i], "--no-gamepad")) m->disable_gamepad = 1;
    else if (!strcmp(argv[i], "--volume") && i+1 < argc) {
      char* end;
      const char* value = argv[++i];
      long volume = strtol(value, &end, 10);
      if (end == value || *end || volume < 0 || volume > 100) {
        fprintf(stderr, "Volume must be between 0 and 100.\n");
        return 2;
      }
      m->volume = (int)volume;
    }
    else if (!strcmp(argv[i], "--background-play")) m->pause_unfocused = 0;
    else if (!strcmp(argv[i], "--no-audio")) m->no_audio = 1;
    else if (!strcmp(argv[i], "--verbose")) m->verbose = 1;
    else if (!strcmp(argv[i], "--trace")) { m->verbose = 1; m->hle_trace = 1; }
    else if (!strcmp(argv[i], "--scale") && i + 1 < argc) m->scale = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--window") && i + 1 < argc) {
      int ww = 0, wh = 0;
      if (sscanf(argv[++i], "%dx%d", &ww, &wh) == 2 && ww >= 320 && wh >= 180) { m->win_w = ww; m->win_h = wh; }
    }
    else if (!strcmp(argv[i], "--fullscreen")) m->start_fullscreen = 1;
    else if (!strcmp(argv[i], "--no-hud")) m->start_hud = 0;
    else if (!strcmp(argv[i], "--frames") && i + 1 < argc) m->max_frames = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--timeout") && i + 1 < argc) m->timeout_sec = atof(argv[++i]);
    else if (!strcmp(argv[i], "--route") && i + 1 < argc) route = argv[++i];
    else if (!strcmp(argv[i], "--nickname") && i + 1 < argc) nickname = argv[++i];
    else if (!strcmp(argv[i], "--shots") && i + 1 < argc) {
      char buf[1024]; strncpy(buf, argv[++i], sizeof buf - 1); buf[sizeof buf - 1] = 0;
      for (char* t = strtok(buf, ","); t && m->shot_n < 64; t = strtok(NULL, ",")) m->shot_frames[m->shot_n++] = strtoull(t, NULL, 10);
    }
    else if (!strcmp(argv[i], "--shot-dir") && i + 1 < argc) m->shot_dir = argv[++i];
  }
  if (m->scale < 1 || m->scale > 8 || m->scale == 5 || m->scale == 7) {
    fprintf(stderr, "Choose scale 1,2,3,4,6 or 8\n");
    return 2;
  }
  snprintf(m->memstick_root, sizeof m->memstick_root, "%s", memstick);
  if (!parse_nickname(m, nickname)) {
    fprintf(stderr, "Use 1 to 8 UTF-16 units for the player name.\n");
    return 2;
  }
  if (strlen(memstick) >= 400) {
    fprintf(stderr, "Save root path too long.\n");
    return 2;
  }
  m->logf = fopen(log_path, "w");
  if (!m->logf) m->logf = stderr;
  if (route) parse_route(m, route);
  if (m->shot_dir) mkdir(m->shot_dir, 0775);
  machine_log(m, "== Nimbus test host NPJH50624 Hunter x Hunter (kit07 + hashi-lib + Eye of Providence) ==\n");
  if (machine_load_program(m) != 0) { machine_fatal(m, "nimbus_psp_get_module failed"); goto done; }
  machine_log(m, "module %s version %s game %s entry=%08x gp=%08x module_info=%08x imports=%u entries=%u\n",
              m->mod->game_id, m->mod->core_version, m->prog->game_id, m->prog->entry_point, m->prog->gp,
              m->prog->module_info_addr, m->prog->import_count, m->prog->entry_count);
  if (!elf_path) elf_path = "work/NPJH50624.elf";
  if (machine_load_elf(m, elf_path) != 0) { machine_fatal(m, "ELF load failed"); goto done; }
  if (!iso_path) iso_path = "../iso_files/NPJH50624.iso";
  machine_open_io(m, iso_path);
  if (m->stop) goto done;
  ge_init(m);
  if (m->stop) goto done;

  // boot thread: module_start(args, argp)
  {
    uint32_t stacksize = 0x40000;
    uint32_t gsp_base = m->stack_next - stacksize;
    m->stack_next = gsp_base;
    HostThread* boot = machine_new_thread(m, m->prog->entry_point, 0, 0, 1, m->prog->gp, gsp_base + stacksize - 0x100);
    if (!boot) { machine_fatal(m, "no boot thread"); goto done; }
    boot->gstack_addr = gsp_base; boot->gstack_size = stacksize;
    uint32_t top = gsp_base + stacksize, k0 = top - 0x100;
    memset(gptr(m, gsp_base), 0xFF, stacksize);
    memset(gptr(m, k0), 0, 0x100);
    wr32(m, k0 + 0xc0, (uint32_t)boot->uid);
    wr32(m, k0 + 0xc8, gsp_base);
    wr32(m, k0 + 0xf8, 0xffffffffu); wr32(m, k0 + 0xfc, 0xffffffffu);
    wr32(m, gsp_base, (uint32_t)boot->uid);
    uint32_t sp = k0 - 64;
    boot->ctx.r[26] = k0; boot->ctx.r[28] = m->prog->gp; boot->ctx.r[29] = sp; boot->ctx.r[30] = sp;
    boot->ctx.r[31] = NIMBUS_PSP_PC_THREAD_EXIT;
    boot->ctx.r[4] = 0; boot->ctx.r[5] = 0;
    m->boot_thread = boot;
    machine_log(m, "boot thread uid=%x entry=%08x sp=%08x k0=%08x\n", boot->uid, m->prog->entry_point, sp, k0);
  }
  machine_schedule(m);

done:
  { uint64_t pic=0, sub=0, ref=0; ge_stats(m, &pic, &sub, &ref);
  machine_log(m, "== exit code=%d fields=%llu frames_drawn=%llu submitted=%llu refused=%llu ==\n",
              m->stop_code, (unsigned long long)m->fields,
              (unsigned long long)pic, (unsigned long long)sub, (unsigned long long)ref); }
  audio_shutdown(m);
  if (m->logf && m->logf != stderr) fclose(m->logf);
  m->logf = NULL;
  ge_shutdown(m);
  if (m->io) hashi_psp_io_destroy(m->io);
  if (m->hostfs) hashi_psp_hostfs_destroy(m->hostfs);
  if (m->disc) hashi_psp_disc_file_close(m->disc);
  return m->stop_code;
}
