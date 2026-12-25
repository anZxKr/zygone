/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "draw.h"

#include "../clawd/splash.h"

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

bool canvas_size(struct canvas *c, int width, int height) {
  if (c->pixels && c->width == width && c->height == height)
    return true;
  free(c->pixels);
  *c = (struct canvas){malloc((size_t)width * (size_t)height * 4), width,
                       height};
  return c->pixels != NULL;
}

uint32_t draw_colour(uint32_t rgb, double alpha) {
  const uint32_t a = (uint32_t)lround(alpha * 255);
  const uint32_t r = (rgb >> 16 & 0xff) * a / 255,
                 g = (rgb >> 8 & 0xff) * a / 255, b = (rgb & 0xff) * a / 255;
  return a << 24 | b << 16 | g << 8 | r;
}

/* colour over *pixel, as much of it as cover of 255. */
static void over(uint32_t *pixel, uint32_t colour, unsigned cover) {
  if (cover == 255 && (*pixel == 0 || colour >> 24 == 255)) {
    *pixel = colour; /* most of a card: nothing to mix */
    return;
  }
  const uint32_t a = (colour >> 24) * cover / 255;
  uint32_t out = 0;
  for (int shift = 0; shift < 32; shift += 8) {
    const uint32_t src = (colour >> shift & 0xff) * cover / 255,
                   dst = *pixel >> shift & 0xff;
    out |= (src + dst * (255 - a) / 255) << shift;
  }
  *pixel = out;
}

/* How far a point is outside a shape, in pixels: negative inside. Its edge
 * then covers a pixel by half a pixel less that distance, which smooths it
 * with one look at each pixel instead of 16. */
typedef double (*distance_fn)(const double *shape, double x, double y);

/* core, if not NULL, is a rectangle x1, y1, x2, y2 inside the shape where
 * nothing is measured: whole there, or, with hollow, not there at all. */
static void fill_core(const struct canvas *c, double x1, double y1, double x2,
                      double y2, distance_fn distance, const double *shape,
                      const double *core, bool hollow, uint32_t colour) {
  const int top = y1 < 1 ? 0 : (int)floor(y1) - 1,
            left = x1 < 1 ? 0 : (int)floor(x1) - 1;
  const int max_y = (int)ceil(y2) < c->height ? (int)ceil(y2) : c->height - 1;
  const int max_x = (int)ceil(x2) < c->width ? (int)ceil(x2) : c->width - 1;
  const bool solid = (colour >> 24) == 0xff;
  for (int py = top; py <= max_y; py++) {
    uint32_t *row = &c->pixels[(size_t)py * (size_t)c->width];
    int cx1 = max_x + 1, cx2 = max_x + 1;
    if (core && core[2] > core[0] && py >= core[1] && py + 1 <= core[3]) {
      const int c0 = (int)ceil(core[0]), c1 = (int)floor(core[2]);
      if (c0 < c1) {
        cx1 = c0 < left ? left : c0 > max_x + 1 ? max_x + 1 : c0;
        cx2 = c1 < cx1 ? cx1 : c1 > max_x + 1 ? max_x + 1 : c1;
      }
    }
    for (int px = left; px < cx1; px++) {
      const double d = 0.5 - distance(shape, px + 0.5, py + 0.5);
      if (d > 0)
        over(&row[px], colour, d >= 1 ? 255 : (unsigned)(d * 255));
    }
    if (!hollow) {
      if (solid)
        for (int px = cx1; px < cx2; px++)
          row[px] = colour;
      else
        for (int px = cx1; px < cx2; px++)
          over(&row[px], colour, 255);
    }
    for (int px = cx2; px <= max_x; px++) {
      const double d = 0.5 - distance(shape, px + 0.5, py + 0.5);
      if (d > 0)
        over(&row[px], colour, d >= 1 ? 255 : (unsigned)(d * 255));
    }
  }
}

static void fill(const struct canvas *c, double x1, double y1, double x2,
                 double y2, distance_fn distance, const double *shape,
                 uint32_t colour) {
  fill_core(c, x1, y1, x2, y2, distance, shape, NULL, false, colour);
}

/* x, y, w, h, radius */
static double round_rect(const double *s, double x, double y) {
  const double hx = s[2] / 2, hy = s[3] / 2, r = s[4];
  const double qx = fabs(x - (s[0] + hx)) - (hx - r),
               qy = fabs(y - (s[1] + hy)) - (hy - r);
  return hypot(fmax(qx, 0), fmax(qy, 0)) + fmin(fmax(qx, qy), 0) - r;
}

/* the outer one, then the inner one */
static double frame(const double *s, double x, double y) {
  return fmax(round_rect(s, x, y), -round_rect(s + 5, x, y));
}

/* cx, cy, radius, half the width: a ring, or a disc with no width */
static double ring(const double *s, double x, double y) {
  const double d = hypot(x - s[0], y - s[1]) - s[2];
  return s[3] > 0 ? fabs(d) - s[3] : d;
}

/* cx, cy, radius */
static double half_disc(const double *s, double x, double y) {
  return fmax(hypot(x - s[0], y - s[1]) - s[2], y - s[1]);
}

/* x0, y0, x1, y1, half the width */
static double segment(const double *s, double x, double y) {
  const double dx = s[2] - s[0], dy = s[3] - s[1], len2 = dx * dx + dy * dy;
  double t = len2 > 0 ? ((x - s[0]) * dx + (y - s[1]) * dy) / len2 : 0;
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  return hypot(x - (s[0] + t * dx), y - (s[1] + t * dy)) - s[4];
}

/* cx, cy, radius, start, sweep, half the width; round at both ends */
static double arc(const double *s, double x, double y) {
  const double dx = x - s[0], dy = y - s[1];
  const double along = fmod(atan2(dy, dx) - s[3] + 4 * M_PI, 2 * M_PI);
  if (along <= s[4])
    return fabs(hypot(dx, dy) - s[2]) - s[5];
  double d = INFINITY;
  for (int end = 0; end < 2; end++) {
    const double a = s[3] + end * s[4];
    d = fmin(d, hypot(x - (s[0] + s[2] * cos(a)), y - (s[1] + s[2] * sin(a))));
  }
  return d - s[5];
}

void draw_round_rect(const struct canvas *c, double x, double y, double w,
                     double h, double radius, uint32_t colour) {
  const double s[] = {x, y, w, h, radius};
  /* Within the corners' reach it is whole. */
  const double core[] = {x + radius, y + 1, x + w - radius, y + h - 1};
  fill_core(c, x, y, x + w, y + h, round_rect, s, core, false, colour);
}

void draw_round_frame(const struct canvas *c, double x, double y, double w,
                      double h, double radius, double width, uint32_t colour) {
  const double inner = radius > width ? radius - width : 0;
  const double s[] = {
      x,    y, w, h, radius, x + width, y + width, w - 2 * width, h - 2 * width,
      inner};
  /* Its inside, past the line and the corners, is not there. */
  const double edge = width + radius + 1,
               core[] = {x + edge, y + edge, x + w - edge, y + h - edge};
  fill_core(c, x, y, x + w, y + h, frame, s, core, true, colour);
}

void draw_circle(const struct canvas *c, double cx, double cy, double radius,
                 uint32_t colour) {
  const double s[] = {cx, cy, radius, 0};
  fill(c, cx - radius, cy - radius, cx + radius, cy + radius, ring, s, colour);
}

void draw_half_disc(const struct canvas *c, double cx, double cy, double radius,
                    uint32_t colour) {
  const double s[] = {cx, cy, radius};
  fill(c, cx - radius, cy - radius, cx + radius, cy, half_disc, s, colour);
}

void draw_ring(const struct canvas *c, double cx, double cy, double radius,
               double width, uint32_t colour) {
  const double out = radius + width / 2;
  const double s[] = {cx, cy, radius, width / 2};
  fill(c, cx - out, cy - out, cx + out, cy + out, ring, s, colour);
}

void draw_segment(const struct canvas *c, double x0, double y0, double x1,
                  double y1, double width, uint32_t colour) {
  const double h = width / 2, s[] = {x0, y0, x1, y1, h};
  fill(c, fmin(x0, x1) - h, fmin(y0, y1) - h, fmax(x0, x1) + h,
       fmax(y0, y1) + h, segment, s, colour);
}

void draw_arc(const struct canvas *c, double cx, double cy, double radius,
              double start, double sweep, double width, uint32_t colour) {
  const double out = radius + width / 2;
  const double s[] = {cx, cy, radius, start, sweep, width / 2};
  fill(c, cx - out, cy - out, cx + out, cy + out, arc, s, colour);
}

void draw_picture(const struct canvas *c, const struct canvas *src, int x,
                  int y, int src_y, int rows) {
  const int start = x < 0 ? -x : 0;
  const int end = x + src->width > c->width ? c->width - x : src->width;
  if (start >= end)
    return;
  const int n = end - start;
  for (int row = 0; row < rows; row++) {
    const int from = src_y + row, to = y + row;
    if (from < 0 || from >= src->height || to < 0 || to >= c->height)
      continue;
    uint32_t *dst =
        &c->pixels[(size_t)to * (size_t)c->width + (size_t)(x + start)];
    const uint32_t *s =
        &src->pixels[(size_t)from * (size_t)src->width + (size_t)start];
    for (int px = 0; px < n; px++) {
      const uint32_t colour = s[px];
      if (!colour)
        continue;
      if ((colour >> 24) == 0xff)
        dst[px] = colour;
      else
        over(&dst[px], colour, 255);
    }
  }
}

double draw_text_width(double size, const char *line) {
  return splash_text_width(size, line);
}

/* The font draws coverage into a grey picture of its own, which then goes over
 * the canvas in the colour asked for. */
void draw_text(const struct canvas *c, double cx, double cy, double size,
               double room, uint32_t colour, const char *line) {
  static uint32_t *grey;
  static size_t grey_cap;
  const double wide = fmin(draw_text_width(size, line), room);
  const int x = (int)floor(cx - wide / 2) - 2, y = (int)floor(cy - size) - 2;
  const int w = (int)ceil(wide) + 4, h = (int)ceil(2 * size) + 4;
  if (w <= 0 || h <= 0)
    return;
  const size_t need = (size_t)w * (size_t)h;
  if (need > grey_cap) {
    uint32_t *grown = realloc(grey, need * 4);
    if (!grown)
      return;
    grey = grown;
    grey_cap = need;
  }
  memset(grey, 0, need * 4);
  splash_text(grey, w, h, cx - x, cy - y, size, room, 0xffffffu, line);
  const int px1 = x < 0 ? -x : 0, py1 = y < 0 ? -y : 0;
  const int px2 = x + w > c->width ? c->width - x : w;
  const int py2 = y + h > c->height ? c->height - y : h;
  for (int py = py1; py < py2; py++) {
    uint32_t *dst = &c->pixels[(size_t)(y + py) * (size_t)c->width];
    const uint32_t *src = &grey[(size_t)py * (size_t)w];
    for (int px = px1; px < px2; px++) {
      const unsigned cover = src[px] & 0xff;
      if (cover)
        over(&dst[x + px], colour, cover);
    }
  }
}
