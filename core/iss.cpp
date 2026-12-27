// RadarMASH - open firmware for the GeekMagic Radar 360.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The orbit model follows "Revisiting Spacetrack Report #3" (Vallado, Crawford, Hujsak and Kelso, AIAA 2006-6753), for
// near-Earth orbits only: the station goes round in an hour and a half.
#include "iss.h"
#include "control.h"
#include "json.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace rm {

static const double PI_D = 3.14159265358979323846, TAU = 2 * PI_D, RAD = PI_D / 180;
// The orbit data is made with the 1972 values for the Earth, so it has to be read back with the same ones.
static const double RE = 6378.135, J2 = 0.001082616, J3 = -0.00000253881, J4 = -0.00000165597, J3OJ2 = J3 / J2;
static const double XKE = 0.07436691613317342;         // 60 / sqrt(RE^3 / 398600.8)

// ---- reading the orbit ----
static bool checksum(const char *l) {
  int sum = 0;
  for (int i = 0; i < 68; i++) sum += l[i] >= '0' && l[i] <= '9' ? l[i] - '0' : l[i] == '-' ? 1 : 0;
  return l[68] == '0' + sum % 10;
}
static double field(const char *l, int from, int to) {   // columns counted from 1, as the format's descriptions do
  char b[20] = "";
  memcpy(b, l + from - 1, (size_t)(to - from + 1));
  return atof(b);
}

static void setUp(Orbit &o) {
  const double cosio = cos(o.inc), sinio = sin(o.inc), c2 = cosio * cosio, c4 = c2 * c2, eo2 = o.ecc * o.ecc, om = 1 - eo2, rt = sqrt(om);
  const double ak = pow(XKE / o.no, 2.0 / 3), d1 = 0.75 * J2 * (3 * c2 - 1) / (rt * om);
  double del = d1 / (ak * ak);
  const double adel = ak * (1 - del * del - del * (1.0 / 3 + 134 * del * del / 81));
  del = d1 / (adel * adel);
  o.no /= 1 + del;
  o.ao = pow(XKE / o.no, 2.0 / 3);
  const double po = o.ao * om, con42 = 1 - 5 * c2, rp = o.ao * (1 - o.ecc), perigee = (rp - 1) * RE;
  o.con41 = -con42 - 2 * c2; o.x1mth2 = 1 - c2; o.x7thm1 = 7 * c2 - 1;
  o.simple = rp < 220 / RE + 1;
  double s = 78 / RE + 1, q = pow(42 / RE, 4);
  if (perigee < 156) { s = perigee < 98 ? 20 : perigee - 78; q = pow((120 - s) / RE, 4); s = s / RE + 1; }
  const double pinv2 = 1 / (po * po), tsi = 1 / (o.ao - s);
  o.eta = o.ao * o.ecc * tsi;
  const double e2 = o.eta * o.eta, ee = o.ecc * o.eta, psi = fabs(1 - e2), coef = q * pow(tsi, 4), coef1 = coef / pow(psi, 3.5);
  const double cc2 = coef1 * o.no * (o.ao * (1 + 1.5 * e2 + ee * (4 + e2)) + 0.375 * J2 * tsi / psi * o.con41 * (8 + 3 * e2 * (8 + e2)));
  o.cc1 = o.bstar * cc2;
  const double cc3 = o.ecc > 1e-4 ? -2 * coef * tsi * J3OJ2 * o.no * sinio / o.ecc : 0;
  o.cc4 = 2 * o.no * coef1 * o.ao * om * (o.eta * (2 + 0.5 * e2) + o.ecc * (0.5 + 2 * e2) - J2 * tsi / (o.ao * psi) *
          (-3 * o.con41 * (1 - 2 * ee + e2 * (1.5 - 0.5 * ee)) + 0.75 * o.x1mth2 * (2 * e2 - ee * (1 + e2)) * cos(2 * o.argp)));
  o.cc5 = 2 * coef1 * o.ao * om * (1 + 2.75 * (e2 + ee) + ee * e2);
  const double t1 = 1.5 * J2 * pinv2 * o.no, t2 = 0.5 * t1 * J2 * pinv2, t3 = -0.46875 * J4 * pinv2 * pinv2 * o.no;
  o.mdot = o.no + 0.5 * t1 * rt * o.con41 + 0.0625 * t2 * rt * (13 - 78 * c2 + 137 * c4);
  o.argpdot = -0.5 * t1 * con42 + 0.0625 * t2 * (7 - 114 * c2 + 395 * c4) + t3 * (3 - 36 * c2 + 49 * c4);
  const double xh = -t1 * cosio;
  o.nodedot = xh + (0.5 * t2 * (4 - 19 * c2) + 2 * t3 * (3 - 7 * c2)) * cosio;
  o.omgcof = o.bstar * cc3 * cos(o.argp);
  o.xmcof = o.ecc > 1e-4 ? -2.0 / 3 * coef * o.bstar / ee : 0;
  o.nodecf = 3.5 * om * xh * o.cc1;
  o.t2cof = 1.5 * o.cc1;
  o.xlcof = -0.25 * J3OJ2 * sinio * (3 + 5 * cosio) / (1 + cosio);
  o.aycof = -0.5 * J3OJ2 * sinio;
  o.delmo = pow(1 + o.eta * cos(o.mo), 3); o.sinmao = sin(o.mo);
  o.d2 = o.d3 = o.d4 = o.t3cof = o.t4cof = o.t5cof = 0;
  if (!o.simple) {
    const double c1 = o.cc1, c1s = c1 * c1;
    o.d2 = 4 * o.ao * tsi * c1s;
    const double t = o.d2 * tsi * c1 / 3;
    o.d3 = (17 * o.ao + s) * t;
    o.d4 = 0.5 * t * o.ao * tsi * (221 * o.ao + 31 * s) * c1;
    o.t3cof = o.d2 + 2 * c1s;
    o.t4cof = 0.25 * (3 * o.d3 + c1 * (12 * o.d2 + 10 * c1s));
    o.t5cof = 0.2 * (3 * o.d4 + 12 * c1 * o.d3 + 6 * o.d2 * o.d2 + 15 * c1s * (2 * o.d2 + c1s));
  }
}

bool parseOrbit(const char *text, size_t len, Orbit &out) {
  const char *l1 = nullptr, *l2 = nullptr, *end = text + len;
  for (const char *p = text; p < end;) {
    const char *e = (const char *)memchr(p, '\n', (size_t)(end - p));
    if (!e) e = end;
    if (e - p >= 69 && p[1] == ' ') { if (p[0] == '1') l1 = p; else if (p[0] == '2') l2 = p; }
    p = e + 1;
  }
  if (!l1 || !l2 || !checksum(l1) || !checksum(l2) || memcmp(l1 + 2, l2 + 2, 5) != 0) return false;
  Orbit o;
  const int yy = (int)field(l1, 19, 20), year = yy < 57 ? 2000 + yy : 1900 + yy;
  long long days = 0;
  for (int y = 1970; y < year; y++) days += (y % 4 == 0 && y % 100 != 0) || y % 400 == 0 ? 366 : 365;
  o.epoch = ((double)days + field(l1, 21, 32) - 1) * 86400.0;
  char b[12];                                             // " 94996-4" is 0.94996e-4
  snprintf(b, sizeof b, "%c.%.5s", l1[53] == '-' ? '-' : '0', l1 + 54);
  o.bstar = (l1[53] == '-' ? -atof(b + 1) : atof(b)) * pow(10, field(l1, 60, 61));
  o.inc = field(l2, 9, 16) * RAD; o.node = field(l2, 18, 25) * RAD;
  snprintf(b, sizeof b, "0.%.7s", l2 + 26); o.ecc = atof(b);
  o.argp = field(l2, 35, 42) * RAD; o.mo = field(l2, 44, 51) * RAD;
  o.no = field(l2, 53, 63) * TAU / 1440;
  if (!(o.no > TAU / 225) || o.no > 0.09 || o.ecc > 0.2) return false;     // not near the Earth, or not an orbit
  setUp(o);
  o.ok = true;
  out = o;
  return true;
}

int orbitAgainIn(int code, bool ok) {
  if (ok) return ISS_ORBIT_EVERY_S;
  return code >= 400 && code < 500 ? 3 * 3600 : 300;                 // turned away: leave them alone for a while. No answer: soon
}

bool orbitAt(const Orbit &o, double unix_s, double km[3]) {
  const double t = (unix_s - o.epoch) / 60, t2 = t * t;
  if (!o.ok || fabs(t) > 30 * 1440) return false;                    // a month on it would be a guess
  const double xmdf = o.mo + o.mdot * t, argpdf = o.argp + o.argpdot * t;
  double argpm = argpdf, mm = xmdf, node = o.node + o.nodedot * t + o.nodecf * t2;
  double ta = 1 - o.cc1 * t, te = o.bstar * o.cc4 * t, tl = o.t2cof * t2;
  if (!o.simple) {
    const double d = o.omgcof * t + o.xmcof * (pow(1 + o.eta * cos(xmdf), 3) - o.delmo), t3 = t2 * t, t4 = t3 * t;
    mm += d; argpm -= d;
    ta -= o.d2 * t2 + o.d3 * t3 + o.d4 * t4;
    te += o.bstar * o.cc5 * (sin(mm) - o.sinmao);
    tl += o.t3cof * t3 + t4 * (o.t4cof + t * o.t5cof);
  }
  const double am = o.ao * ta * ta;
  double em = o.ecc - te;
  if (em >= 1 || em < -0.001 || am < 0.95) return false;
  if (em < 1e-6) em = 1e-6;
  mm += o.no * tl;
  const double axnl = em * cos(argpm), k = 1 / (am * (1 - em * em)), aynl = em * sin(argpm) + k * o.aycof;
  const double u = fmod(mm + argpm + k * o.xlcof * axnl, TAU);
  double eo = u, se = 0, ce = 0;
  for (int i = 0; i < 10; i++) {
    se = sin(eo); ce = cos(eo);
    double d = (u - aynl * ce + axnl * se - eo) / (1 - ce * axnl - se * aynl);
    if (d > 0.95) d = 0.95; else if (d < -0.95) d = -0.95;
    eo += d;
    if (fabs(d) < 1e-12) break;
  }
  const double ecose = axnl * ce + aynl * se, esine = axnl * se - aynl * ce, el2 = axnl * axnl + aynl * aynl, pl = am * (1 - el2);
  if (pl < 0) return false;
  const double rl = am * (1 - ecose), betal = sqrt(1 - el2), f = esine / (1 + betal);
  const double sinu = am / rl * (se - aynl - axnl * f), cosu = am / rl * (ce - axnl + aynl * f);
  const double sin2u = 2 * cosu * sinu, cos2u = 1 - 2 * sinu * sinu, p1 = 0.5 * J2 / pl, p2 = p1 / pl;
  const double cosip = cos(o.inc), sinip = sin(o.inc);
  const double r = rl * (1 - 1.5 * p2 * betal * o.con41) + 0.5 * p1 * o.x1mth2 * cos2u;
  const double su = atan2(sinu, cosu) - 0.25 * p2 * o.x7thm1 * sin2u, xn = node + 1.5 * p2 * cosip * sin2u, xi = o.inc + 1.5 * p2 * cosip * sinip * cos2u;
  if (r < 1) return false;
  const double ss = sin(su), cs = cos(su), sn = sin(xn), cn = cos(xn), si = sin(xi), ci = cos(xi);
  km[0] = r * RE * (-sn * ci * ss + cn * cs); km[1] = r * RE * (cn * ci * ss + sn * cs); km[2] = r * RE * si * ss;
  return true;
}

// ---- from the ground ----
static double dot(const double *a, const double *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

bool lookAt(const Orbit &o, double lat, double lon, double unix_s, SkyLook &out) {
  double p[3];
  if (!orbitAt(o, unix_s, p)) return false;
  const double n = unix_s / 86400.0 + 2440587.5 - 2451545.0;                  // days since noon on 1 January 2000
  const double g = fmod(357.528 + 0.9856003 * n, 360) * RAD, l = (280.46 + fmod(0.9856474 * n, 360) + 1.915 * sin(g) + 0.02 * sin(2 * g)) * RAD;
  const double tilt = (23.439 - 4e-7 * n) * RAD, sun[3] = {cos(l), cos(tilt) * sin(l), sin(tilt) * sin(l)};
  const double th = (fmod(280.46061837 + 360.98564736629 * n, 360) + lon) * RAD, la = lat * RAD;
  const double st = sin(th), ct = cos(th), sl = sin(la), cl = cos(la);
  const double A = 6378.137, F2 = 0.00669437999014, N = A / sqrt(1 - F2 * sl * sl);         // the ground is not quite a sphere
  const double here[3] = {N * cl * ct, N * cl * st, N * (1 - F2) * sl}, d[3] = {p[0] - here[0], p[1] - here[1], p[2] - here[2]};
  const double up[3] = {cl * ct, cl * st, sl}, east[3] = {-st, ct, 0}, north[3] = {-sl * ct, -sl * st, cl};
  const double R = sqrt(dot(d, d));
  out.km = (float)R;
  out.el = (float)(asin(dot(d, up) / R) / RAD);
  double az = atan2(dot(d, east), dot(d, north)) / RAD;
  out.az = (float)(az < 0 ? az + 360 : az);
  out.sun_el = (float)(asin(dot(sun, up)) / RAD);
  const double along = dot(p, sun);
  out.sunlit = along > 0 || dot(p, p) - along * along > A * A;
  double c = -dot(d, sun) / R;
  c = c > 1 ? 1 : c < -1 ? -1 : c;
  out.mag = (float)(-1.8 + 5 * log10(R / 1000) + 0.0125 * (acos(c) / RAD - 90));
  return true;
}

// ---- finding passes ----
void IssWatch::search(double lat, double lon, long long from) {
  lat_ = lat; lon_ = lon; nfound_ = 0;
  at_ = orbit.ok ? from : 0; end_ = from + ISS_DAYS * 86400LL;
}

bool IssWatch::more(int steps) {
  if (!at_) return true;
  SkyLook l;
  for (; steps > 0 && at_ < end_ && nfound_ < ISS_PASSES; steps--) {
    if (!lookAt(orbit, lat_, lon_, (double)at_, l)) { at_ = 0; n = 0; return true; }       // an orbit too old to use
    if (l.el < ISS_HORIZON_DEG) { at_ += l.el < -25 ? 240 : 60; continue; }                // far below: it cannot be up for minutes
    // Up. Go back to where it rose, then along the whole pass.
    long long t = at_ - 60;
    IssPass p;
    bool up = false;
    for (;; t += 2, steps--) {
      if (!lookAt(orbit, lat_, lon_, (double)t, l)) break;
      if (l.el >= ISS_HORIZON_DEG) up = true; else if (up) break;
      if (!l.visible()) { if (p.from) p.to = p.to ? p.to : t - 2; continue; }
      if (!p.from) { p.from = t; p.from_az = l.az; }
      p.to = 0; p.to_az = l.az;
      if (l.el > p.best_el) { p.best_el = l.el; p.best_az = l.az; p.best = t; }
      if (l.mag < p.mag) p.mag = l.mag;
    }
    if (p.from && !p.to) p.to = t - 2;
    if (p.from && p.to - p.from >= 20) found_[nfound_++] = p;
    at_ = t + 45 * 60;                                                                     // it is an hour and a half until the next
  }
  if (at_ < end_ && nfound_ < ISS_PASSES) return false;
  memcpy(pass, found_, sizeof pass);
  n = nfound_; at_ = 0; track_for = 0;
  return true;
}

// ---- clouds, and whether to bother ----
bool parseClouds(const char *text, size_t len, IssWatch &w) {
  json::Span root = json::parse(text, len), hourly, times, cover, v;
  double d;
  if (!json::isObject(root) || !json::member(root, "hourly", hourly) || !json::member(hourly, "time", times) || !json::isArray(times) ||
      !json::member(hourly, "cloud_cover", cover) || !json::isArray(cover)) return false;
  const char *it = nullptr;
  if (!json::element(times, it, v) || !json::number(v, d) || d < 1e9 || d > 1e11) return false;
  const long long from = (long long)d;
  uint8_t got[sizeof w.cloud];
  int k = 0;
  it = nullptr;
  while (k < (int)sizeof got && json::element(cover, it, v)) {
    if (!json::number(v, d) || !(d >= 0 && d <= 100)) break;                                // the far end can be null
    got[k++] = (uint8_t)d;
  }
  if (!k) return false;
  memcpy(w.cloud, got, (size_t)k);
  w.clouds = k; w.cloud_from = from;
  return true;
}
int IssWatch::cloudAt(long long when) const {
  const long long s = when - cloud_from, i = s / 3600;
  if (!clouds || s < 0 || i >= clouds) return -1;
  const int a = cloud[i], b = i + 1 < clouds ? cloud[i + 1] : a;                           // between two hours, part of each: they can be 0 and 100
  return a + (int)((b - a) * (s % 3600) / 3600);
}
IssSky IssWatch::skyFor(const IssPass &p) const {
  int c = cloudAt(p.best);
  if (c < 0) return IssSky::Unknown;
  if (p.from - now < 3600 && cloud_now > c) c = cloud_now;                                 // nearly time: what the sky is really like counts too
  return c < 30 ? IssSky::Clear : c <= 70 ? IssSky::Maybe : IssSky::Cloudy;
}
bool IssWatch::worthIt(const Settings &s, const IssPass &p) const {
  return p.best_el >= s.iss_min_el && p.mag <= ISS_FAINT && (double)p.from - orbit.epoch < 7 * 86400.0;
}
const IssPass *IssWatch::next() const {
  if (previewing()) return &try_;
  for (int i = 0; i < n; i++) if (pass[i].to >= now) return &pass[i];
  return nullptr;
}
bool IssWatch::showing(const Settings &s) const {
  const IssPass *p = next();
  return p && p->from - now <= (s.iss_show_min > 1 ? s.iss_show_min : 1) * 60LL;
}

const char *issBrightness(float mag) { return mag <= -3 ? "very bright" : mag <= -2 ? "bright" : mag <= ISS_FAINT ? "fairly bright" : "faint"; }
const char *compass16(float deg) {
  static const char *const N[] = {"N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE", "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"};
  return N[(((int)floorf(deg / 22.5f + 0.5f)) % 16 + 16) % 16];
}
static void hourMin(long long unix_s, int offset_min, char out[8]) {
  const int m = clockMinutes(unix_s, offset_min);
  if (m < 0) snprintf(out, 8, "--:--"); else snprintf(out, 8, "%02d:%02d", m / 60 % 24, m % 60);
}

// ---- once a frame ----
void skyPoint(float az, float el, float &x, float &y) {
  const float r = (90 - (el < 0 ? 0 : el)) / 90, a = az * (float)RAD;
  x = sinf(a) * r; y = -cosf(a) * r;
}
void IssWatch::trackPass(const IssPass &p, double lat, double lon) {
  tracked = 0; track_for = p.from;
  SkyLook l;
  for (int i = 0; i < TRACK; i++)
    if (lookAt(orbit, lat, lon, (double)p.from + (double)(p.to - p.from) * i / (TRACK - 1), l)) { skyPoint(l.az, l.el, track_x[tracked], track_y[tracked]); tracked++; }
}

static bool same(long long a, long long b) { return a && llabs(a - b) < 600; }   // a fresh orbit moves a pass by seconds

bool IssWatch::preview(uint32_t now_ms) {
  if (!previewing()) {                                                       // (pressed again during one: the same pass, from the start)
    const IssPass *p = nullptr;
    for (int i = 0; i < n; i++)                                              // the highest there is: it crosses the most sky
      if (pass[i].from > now && (!p || pass[i].best_el > p->best_el)) p = &pass[i];
    if (!p) return false;
    try_ = *p; try_page_ = false;
  }
  try_on_ = true; try_ms_ = now_ms;
  return true;
}
// A preview is the pass itself at another time: a short countdown, then the whole of it in under a minute.
double IssWatch::previewTime(uint32_t now_ms) {
  const int32_t for_ms = (int32_t)(now_ms - try_ms_), wait_ms = 5000, play_ms = 45000;
  if (for_ms >= wait_ms + play_ms) return 0;
  if (for_ms < wait_ms) return (double)try_.from - (wait_ms - for_ms) / 1000.0;
  return (double)try_.from + (double)(try_.to - try_.from) * (for_ms - wait_ms) / play_ms;
}

void IssWatch::tick(Radar &r, const Watch &w, double lat, double lon, long long unix_now, int offset_min, bool night, uint32_t now_ms) {
  now = unix_now; utc_offset_min = offset_min;
  const bool clear = r.notice_clear;
  r.notice_clear = false;
  line1_[0] = 0;
  if (previewing()) {
    const double t = r.set.iss && !w.away ? previewTime(now_ms) : 0;
    if (t > 0 && (!try_page_ || r.page == (uint8_t)Page::Iss)) {
      if (!try_page_) { try_page_ = true; try_from_page_ = r.page; setPage(r, Page::Iss, now_ms); }
      now = (long long)t;
      if (track_for != try_.from) trackPass(try_, lat, lon);
      lookAt(orbit, lat, lon, t, at);
      r.page_since_ms = now_ms;
      return;
    }
    if (r.page == (uint8_t)Page::Iss) setPage(r, (Page)try_from_page_, now_ms);      // finished: back to where it was started from
    try_on_ = try_page_ = false; track_for = 0; at = SkyLook();
  }
  const bool ours = r.page == (uint8_t)Page::Iss;
  if (!r.set.iss) { if (ours) setPage(r, Page::Radar, now_ms); took_ = false; return; }
  if (!at.km || now_ms - looked_ms_ >= 500) { looked_ms_ = now_ms; if (!lookAt(orbit, lat, lon, (double)now, at)) at = SkyLook(); }
  const IssPass *p = next();
  if (took_ && (!ours || !p || !same(shown_, p->from))) {                    // over, or the user has gone elsewhere
    if (ours) setPage(r, Page::Radar, now_ms);
    took_ = false;
  }
  if (!p) return;
  if (showing(r.set)) {
    if (!same(track_for, p->from)) trackPass(*p, lat, lon);
    if (ours) r.page_since_ms = now_ms;                                      // the page timer waits until it is over
  }
  while (p < pass + n && !worthIt(r.set, *p)) p++;                           // a poor pass must not hide the good one after it
  if (p == pass + n) return;
  const long long to_go = p->from - now;
  const IssSky sky = skyFor(*p);
  if (sky == IssSky::Cloudy || sky == IssSky::Unknown) return;
  const bool fresh = (double)now - orbit.epoch < 5 * 86400.0;                // still right to within seconds
  if (to_go > 0 && r.set.iss_show_min && to_go <= r.set.iss_show_min * 60LL && sky == IssSky::Clear && fresh && (!night || r.set.iss_night) &&
      !same(shown_, p->from) && !w.away && !w.alerting()) {
    shown_ = p->from; took_ = true;
    setPage(r, Page::Iss, now_ms);
    return;
  }
  // Which notice there should be, if any. It stays until a press clears it, its time is over or the sky clouds over, and
  // a cleared one only comes back if a doubtful sky has turned out clear.
  const int m = clockMinutes(now, offset_min);
  uint8_t kind = 0;
  if (to_go > 0 && r.set.iss_notice_min && to_go <= r.set.iss_notice_min * 60LL) kind = same(shown_, p->from) ? 0 : 2;
  else if (r.set.iss_evening && isNight(2, m, Weather(), r.set.iss_from_min, r.set.iss_until_min) && to_go > 2 * 3600 && to_go < 14 * 3600) kind = 1;
  if (!kind) return;
  if (clear) { cleared_ = p->from; cleared_kind_ = kind; cleared_sky_ = sky; }
  if (same(cleared_, p->from) && cleared_kind_ == kind && !(cleared_sky_ == IssSky::Maybe && sky == IssSky::Clear)) return;
  char hm[8];
  hourMin(p->from, offset_min, hm);
  if (kind == 2) {
    snprintf(line1_, sizeof line1_, "ISS IN %d MIN", (int)((to_go + 59) / 60));
    snprintf(line2_, sizeof line2_, "%s  %d\xF8 up  %s%s", compass16(p->from_az), (int)lroundf(p->best_el), issBrightness(p->mag), sky == IssSky::Maybe ? "  cloud?" : "");
  } else {
    snprintf(line1_, sizeof line1_, "ISS %s", clockMinutes(p->from, offset_min) < m ? "TOMORROW" : "TONIGHT");
    snprintf(line2_, sizeof line2_, "%s  %s  %d\xF8 up  %s", hm, compass16(p->from_az), (int)lroundf(p->best_el), sky == IssSky::Clear ? "likely clear" : "maybe cloudy");
  }
}

void IssWatch::notice(Radar &r) const {
  r.notice_up = line1_[0] && !r.alert[0] && r.page != (uint8_t)Page::Iss;      // an emergency or a visitor has the space first
  if (!r.notice_up) return;
  snprintf(r.alert, sizeof r.alert, "%s", line1_);
  snprintf(r.alert2, sizeof r.alert2, "%s", line2_);
  r.alert_style = 1;
}

// ---- the page ----
static const Color COL_RING = rgb(0, 120, 60), COL_FAINT = rgb(0, 60, 30), COL_DIM = rgb(0, 150, 80), COL_TEXT = rgb(230, 230, 230), COL_HI = rgb(255, 240, 80);
static const Color COL_BLUE = rgb(120, 220, 255), COL_AMBER = rgb(255, 190, 60), COL_GREY = rgb(150, 150, 150);
static const char *skyText(IssSky s) { return s == IssSky::Clear ? "clear" : s == IssSky::Maybe ? "maybe" : s == IssSky::Cloudy ? "cloudy" : "?"; }
static Color skyColor(IssSky s) { return s == IssSky::Clear ? COL_HI : s == IssSky::Maybe ? COL_AMBER : COL_GREY; }

// The station, much simplified: a body with one broad solar panel on each side, tilted as if in flight. Each pixel's share
// of a shape comes from its distance to the shape's edge, which makes the tilted edges smooth. The black edge keeps it
// clear of its own path.
static void drawStation(Canvas &c, int x, int y, Color panels = rgb(255, 190, 60), Color body = rgb(230, 230, 230)) {
  const int R = 18;
  if (c.skip(x - R, y - R, x + R, y + R, c.record ? mixIn(mixIn(mixIn(29, (uint32_t)x), (uint32_t)y), panels) : 0)) return;
  const float co = 0.819f, si = -0.574f;                    // 35 degrees up to the right
  auto edge = [](float px, float py, float hw, float hh) { const float a = fabsf(px) - hw, b = fabsf(py) - hh; return a > b ? a : b; };
  auto part = [](float d) { return d <= -0.5f ? 255 : d >= 0.5f ? 0 : (int)((0.5f - d) * 255); };
  for (int dy = -R; dy <= R; dy++) {
    if (!c.hasRow(y + dy)) continue;
    for (int dx = -R; dx <= R; dx++) {
      const float u = dx * co + dy * si, v = -dx * si + dy * co, side = fabsf(u) - 10;       // along the station, and across it
      const float panel = edge(side, v, 4, 7), beam = edge(u, v, 10, 1), hull = edge(u, v, 3, 6);
      const float gilt = panel < beam ? panel : beam, all = gilt < hull ? gilt : hull;
      if (all > 2) continue;
      c.blend(x + dx, y + dy, 0, part(all - 1.5f));
      c.blend(x + dx, y + dy, panels, part(gilt));
      if (panel < 0) c.blend(x + dx, y + dy, 0, part(fabsf(side) - 0.2f) / 2);              // the join down the middle of a panel
      c.blend(x + dx, y + dy, body, part(hull));
    }
  }
}

static void drawSkyView(Canvas &c, const Radar &r, const IssWatch &w, const IssPass &p) {
  const float cx = 180, cy = 134, R = 116;
  auto X = [&](float x) { return cx + x * R; };
  auto Y = [&](float y) { return cy + y * R; };
  c.ring(cx, cy, R, COL_RING); c.ring(cx, cy, R * 2 / 3, COL_FAINT); c.ring(cx, cy, R / 3, COL_FAINT);        // the horizon, 30 and 60 degrees up
  c.line(cx - R, cy, cx + R, cy, COL_FAINT); c.line(cx, cy - R, cx, cy + R, COL_FAINT);
  static const char *const NESW[] = {"N", "E", "S", "W"};
  for (int i = 0; i < 4; i++) {
    const float a = i * (float)PI_D / 2;
    c.textCentred((int)(cx + sinf(a) * (R - 9)), (int)(cy - cosf(a) * (R - 9)) - lineHeight(1) / 2, NESW[i], 1, COL_DIM);
  }
  for (int i = 1; i < w.tracked; i++)
    for (int k = 0; k < 2; k++) c.line(X(w.track_x[i - 1]) + k, Y(w.track_y[i - 1]), X(w.track_x[i]) + k, Y(w.track_y[i]), COL_BLUE);
  char line[48], hm[8];
  if (w.tracked > 3) {                                    // an arrowhead at the far end says which way it goes
    const int e = w.tracked - 1;
    float dx = w.track_x[e] - w.track_x[e - 3], dy = w.track_y[e] - w.track_y[e - 3], len = sqrtf(dx * dx + dy * dy);
    if (len > 1e-4f) {
      dx /= len; dy /= len;
      const float tx = X(w.track_x[e]), ty = Y(w.track_y[e]);
      c.triangle(tx + dx * 7, ty + dy * 7, tx - dy * 5, ty + dx * 5, tx + dy * 5, ty - dx * 5, COL_BLUE);
    }
    c.disc(X(w.track_x[0]), Y(w.track_y[0]), 3.5f, COL_BLUE);
  }
  const bool on = w.now >= p.from;
  if (on) {
    float x, y;
    skyPoint(w.at.az, w.at.el, x, y);
    drawStation(c, (int)lroundf(X(x)), (int)lroundf(Y(y)));
  }
  const long long s = on ? p.to - w.now : p.from - w.now;
  if (!on && s <= 60) snprintf(line, sizeof line, "Look %s now", compass16(p.from_az));
  else snprintf(line, sizeof line, on ? "ISS up %d:%02d" : "ISS in %d:%02d", (int)(s / 60), (int)(s % 60));
  c.textCentred(180, 256, line, 2, COL_HI);
  const bool miles = imperialUnits(r.set.units);
  if (on) snprintf(line, sizeof line, "%s %d\xF8 %d %s", compass16(w.at.az), (int)lroundf(w.at.el), miles ? distanceMiles(w.at.km) : (int)w.at.km, miles ? "mi" : "km");
  else snprintf(line, sizeof line, "%s to %s", compass16(p.from_az), compass16(p.to_az));
  c.textCentred(180, 258 + lineHeight(2), line, 2, COL_TEXT);
  const IssSky sky = w.skyFor(p);
  const int y = 262 + 2 * lineHeight(2);
  if (w.previewing()) { c.textCentred(180, y, "preview: press to stop", 1, COL_AMBER); return; }
  hourMin(p.from, w.utc_offset_min, hm);
  snprintf(line, sizeof line, "%s  %d\xF8  %s  %s", hm, (int)lroundf(p.best_el), issBrightness(p.mag), sky == IssSky::Unknown ? "no forecast" : skyText(sky));
  c.textCentred(180, y, line, 1, skyColor(sky));
}

IssSky IssWatch::viewNow() const {
  if (!at.visible()) return IssSky::Cloudy;                                  // daylight here, shadow there, or too low: as good as cloud
  int k = cloudAt(now);
  if (cloud_now > k) k = cloud_now;
  return k < 0 ? IssSky::Maybe : k < 30 ? IssSky::Clear : k <= 70 ? IssSky::Maybe : IssSky::Cloudy;
}

void drawIssMarker(Canvas &c, const Radar &r, const IssWatch &w) {
  if (!r.set.iss || !r.set.iss_marker || w.previewing() || w.at.el <= 0 || !w.at.km) return;
  const float el = w.at.el * (float)RAD, az = w.at.az * (float)RAD, sa = sinf(az), ca = cosf(az);
  // The spot it is above. That is seldom on the map, so it mostly rides the rim in the right direction, a little further
  // in at the top and the bottom, where the range and the clock are.
  const float ground = 6371 * atan2f(w.at.km * cosf(el), 6371 + w.at.km * sinf(el));
  float side = (fabsf(sa) - 0.3f) / 0.3f;
  side = side < 0 ? 0 : side > 1 ? 1 : side;
  const float rim = 112 + 40 * side, out = ground * RADAR_RADIUS / r.range_km, at_r = out < rim ? out : rim;
  const int x = (int)lroundf(CENTRE + sa * at_r), y = (int)lroundf(CENTRE - ca * at_r);
  const IssSky view = w.viewNow();
  const Color col = skyColor(view);
  drawStation(c, x, y, col, view == IssSky::Cloudy ? COL_GREY : COL_TEXT);
  char line[24];
  const bool miles = imperialUnits(r.set.units);
  snprintf(line, sizeof line, "ISS %d %s", miles ? distanceMiles(w.at.km) : (int)w.at.km, miles ? "mi" : "km");
  c.textCentred(x - (int)lroundf(sa * 28 * side), ca > 0 ? y + 16 : y - 16 - lineHeight(1), line, 1, col);       // towards the middle, to stay on the glass
}

void drawIss(Canvas &c, const Radar &r, const PageData &d) {
  c.fill(rgb(0, 0, 0));
  static const IssWatch nothing = IssWatch();
  const IssWatch &w = d.iss ? *d.iss : nothing;
  const IssPass *p = w.next();
  if (p && w.showing(r.set) && w.tracked) { drawSkyView(c, r, w, *p); return; }
  c.ring(CENTRE, CENTRE, RADAR_RADIUS, COL_RING);
  const int tw = Canvas::textWidth("ISS", 3), tx = 180 - (30 + 10 + tw) / 2;
  drawStation(c, tx + 15, 39 + lineHeight(3) / 2);
  c.text(tx + 40, 40, "ISS", 3, COL_HI);
  c.textCentred(180, 42 + lineHeight(3), "when it can be seen", 1, COL_DIM);
  if (!p) {
    c.textCentred(180, 160, !d.wx_wanted ? "set your position first" : !w.orbit.ok ? (w.no_orbit ? "no orbit yet, will try again" : "getting the orbit") : "none in the next few days", 1, COL_DIM);
    return;
  }
  static const char *const DAYS[] = {"Thu", "Fri", "Sat", "Sun", "Mon", "Tue", "Wed"};      // 1 January 1970 was a Thursday
  char line[48], hm[8];
  int row = 0;
  for (int i = 0; i < w.n && row < 6; i++) {
    const IssPass &q = w.pass[i];
    if (q.to < w.now) continue;
    const long long day = (q.from + w.utc_offset_min * 60LL) / 86400;
    const IssSky sky = w.skyFor(q);
    const bool good = w.worthIt(r.set, q);
    hourMin(q.from, w.utc_offset_min, hm);
    snprintf(line, sizeof line, "%s %s  %d\xF8 %s", DAYS[day % 7], hm, (int)lroundf(q.best_el), compass16(q.best_az));
    const int y = 92 + row++ * 34;
    c.textCentred(180, y, line, 2, good ? skyColor(sky) : COL_GREY);
    // Clouds more than two days off are little better than a guess, and say so.
    snprintf(line, sizeof line, "%s, %s%s", issBrightness(q.mag), sky == IssSky::Unknown ? "no forecast" : skyText(sky), sky != IssSky::Unknown && q.from - w.now > 2 * 86400 ? " so far" : "");
    c.textCentred(180, y + lineHeight(2) + 1, line, 1, good ? COL_TEXT : COL_GREY);
  }
}

size_t issJson(const Settings &s, const IssWatch &w, char *out, size_t n) {
  size_t k = 0;
  bool ok = n > 0;
  auto add = [&](const char *fmt, auto... args) {
    if (!ok) return;
    const int g = snprintf(out + k, n - k, fmt, args...);
    if (g < 0 || (size_t)g >= n - k) ok = false; else k += (size_t)g;
  };
  add("{\"on\":%s,\"orbit_age_h\":%d,\"passes\":[", s.iss ? "true" : "false", w.orbit.ok ? (int)(((double)w.now - w.orbit.epoch) / 3600) : -1);
  bool first = true;
  for (int i = 0; i < w.n; i++) {
    const IssPass &p = w.pass[i];
    if (p.to < w.now) continue;
    add("%s{\"from\":%lld,\"to\":%lld,\"best\":%lld,\"height\":%d,\"look\":\"%s\",\"toward\":\"%s\",\"magnitude\":%.1f,\"cloud\":%d,\"sky\":\"%s\",\"worth_it\":%s}",
        first ? "" : ",", p.from, p.to, p.best, (int)lroundf(p.best_el), compass16(p.from_az), compass16(p.to_az), (double)p.mag, w.cloudAt(p.best),
        w.skyFor(p) == IssSky::Unknown ? "unknown" : skyText(w.skyFor(p)), w.worthIt(s, p) ? "true" : "false");
    first = false;
  }
  add("%s", "]}");
  if (!ok) { if (n) out[0] = 0; return 0; }
  return k;
}

}  // namespace rm
