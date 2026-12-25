/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* The keyboard and More are drawn from kept pictures. After each of many
 * random touches, what they show has to be what a draw with nothing kept
 * gives, or something they were drawn from changed and nobody noticed. */
#include "../src/include/control.h"
#include "../src/server/internal.h"
#include "../src/server/menu.h"
#include "../src/server/osk.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct server server;
static struct canvas card, keys; /* what the panel was last given */

static void given(struct canvas *to, const uint32_t *pixels, int width,
                  int height) {
  free(to->pixels);
  *to = (struct canvas){0};
  if (!pixels)
    return;
  const size_t size = (size_t)width * (size_t)height * 4;
  *to = (struct canvas){malloc(size), width, height};
  memcpy(to->pixels, pixels, size);
}
static void menu(struct panel *panel, const uint32_t *pixels, int width,
                 int height, int x, int y, double density) {
  (void)panel, (void)x, (void)y, (void)density;
  given(&card, pixels, width, height);
}
static void keyboard(struct panel *panel, const uint32_t *pixels, int width,
                     int height, int x, int y, double density) {
  (void)panel, (void)x, (void)y, (void)density;
  given(&keys, pixels, width, height);
}
static void button(struct panel *panel, const uint32_t *pixels, int width,
                   int height, int x, int y, double density) {
  (void)panel, (void)pixels, (void)width, (void)height, (void)x, (void)y;
  (void)density;
}

/* The rest of the server, as far as these two ask it. */
static struct {
  wl_event_loop_idle_func_t call;
  void *data;
} idles[8];
static int waiting;
struct wl_event_source *wl_event_loop_add_idle(struct wl_event_loop *loop,
                                               wl_event_loop_idle_func_t call,
                                               void *data) {
  (void)loop;
  idles[waiting].call = call;
  idles[waiting++].data = data;
  return (struct wl_event_source *)idles;
}
struct wl_event_source *wl_event_loop_add_timer(struct wl_event_loop *loop,
                                                wl_event_loop_timer_func_t call,
                                                void *data) {
  (void)loop, (void)call, (void)data;
  return (struct wl_event_source *)idles;
}
int wl_event_source_remove(struct wl_event_source *source) {
  (void)source;
  return 0;
}
int wl_event_source_timer_update(struct wl_event_source *source, int ms) {
  (void)source, (void)ms;
  return 0;
}
void keyboard_key(struct server *s, uint32_t code, bool down) {
  (void)s, (void)code, (void)down;
}
void keyboard_caps(struct server *s, bool on) { (void)s, (void)on; }
void server_damage_all(struct server *s) { (void)s; }
void shell_resized(struct server *s) { (void)s; }
static void setting(void *data, int kind, int value) {
  (void)data;
  if (kind == CONTROL_BRIGHTNESS)
    server.menu.brightness = value;
  else if (kind == CONTROL_CUTOUT)
    server.panel->top = value ? 0 : server.panel->camera;
  menu_draw(&server);
}

static void forget(struct canvas *c) {
  free(c->pixels);
  *c = (struct canvas){0};
}

/* A row drawn at another place rounds a pixel's edge the other way: 1 of 255
 * is the same. */
static bool same(const struct canvas *a, const struct canvas *b) {
  if (a->width != b->width || a->height != b->height)
    return false;
  const uint8_t *p = (const uint8_t *)a->pixels,
                *q = (const uint8_t *)b->pixels;
  for (size_t i = 0; i < (size_t)a->width * (size_t)a->height * 4; i++)
    if (abs(p[i] - q[i]) > 1)
      return false;
  return true;
}

static bool fresh(int width, int height, int step, const char *what) {
  const struct canvas had_card = card, had_keys = keys;
  card = keys = (struct canvas){0};
  osk_forget(&server);
  forget(&server.menu.card);
  forget(&server.menu.list);
  menu_draw(&server);
  osk_draw(&server);
  const bool ok = same(&had_card, &card) && same(&had_keys, &keys);
  if (!ok)
    printf("%dx%d, step %d, %s: not what a new draw gives\n", width, height,
           step, what);
  free(had_card.pixels);
  free(had_keys.pixels);
  return ok;
}

static bool touches(int width, int height, int steps) {
  struct panel panel = {.width = width,
                        .height = height,
                        .zoom = 100,
                        .density = 100,
                        .camera = 80,
                        .top = 80,
                        .menu = menu,
                        .keyboard = keyboard,
                        .button = button};
  server = (struct server){.panel = &panel, .shown = true};
  server.menu.brightness = 50;
  server.menu.placed = server.menu.left = true; /* and at the top: place 0 */
  server.pointer.speed = 1;
  server.events.setting = setting;
  const double u = menu_u(width, height);
  bool down[3] = {false}, on_card = false, ok = true;
  double y = 0;
  osk_show(&server, true);
  for (int step = 0; ok && step < steps; step++) {
    const int finger = rand() % 3, dice = rand() % 10;
    const char *what = "a key";
    double bx, by, cx, cy;
    menu_button_at(width, height, osk_height(&server), 0, 0, &bx, &by);
    menu_card_at(width, height, bx, by, &cx, &cy);
    if (on_card) {
      y += (rand() % 61 - 30) * u;
      on_card = dice < 7;
      what = on_card ? "a scroll" : "a lift from the card";
      menu_finger(&server, on_card, cx + 280 * u, y);
    } else if (server.menu.open && dice < 7) {
      what = "a press on the card";
      y = cy + (dice ? MENU_LIST_Y + rand() % MENU_LIST_H : MENU_TAB_Y + 9) * u;
      on_card = menu_wants(&server, cx + (rand() % 8 * 40 + 12) * u, y);
    } else if (dice == 9) {
      what = "the keyboard comes or goes";
      osk_show(&server, !server.osk.shown);
      memset(down, 0, sizeof(down));
    } else if (dice == 7) {
      what = "a setting";
      setting(NULL, rand() % 2 ? CONTROL_BRIGHTNESS : CONTROL_CUTOUT,
              rand() % 2 * 40);
    } else if (dice == 8) {
      what = "the menu on More, or away";
      server.menu.open = !server.menu.open;
      server.menu.tab = MENU_MORE;
      menu_draw(&server);
    } else if (down[finger]) {
      osk_lift(&server, finger);
      down[finger] = false;
    } else if (server.osk.shown) {
      down[finger] = osk_wants(&server, finger, rand() % width,
                               height - 1 - rand() % osk_height(&server));
    }
    while (waiting) {
      waiting--;
      idles[waiting].call(idles[waiting].data);
    }
    /* Not each time, or nothing would ever be kept for long. */
    if (rand() % 3 == 0)
      ok = fresh(width, height, step, what);
  }
  osk_show(&server, false);
  server.menu.open = false;
  menu_draw(&server);
  free(card.pixels);
  free(keys.pixels);
  card = keys = (struct canvas){0};
  return ok;
}

int main(void) {
  srand(1);
  /* The second has rows of More that are no whole number of pixels. */
  return touches(720, 1600, 500) && touches(720, 1520, 500) ? 0 : 1;
}
