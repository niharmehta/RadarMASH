// RadarMASH - open firmware for the GeekMagic Radar 360.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../core/iss.h"
#include "../core/config.h"
#include "../core/control.h"
#include "../core/json.h"
#include "test.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <memory>
#include <string>
#include <vector>

using namespace rm;

namespace {
const char ORBIT[] =
    "ISS (ZARYA)             \r\n"
    "1 25544U 98067A   26361.57230339  .00004973  00000+0  94996-4 0  9993\r\n"
    "2 25544  51.6325  62.9168 0006527 173.3983 186.7093 15.50017779601733\r\n";
const double LAT = 34.05, LON = -118.24;                   // Los Angeles
const long long START = 1798410000;                        // 27 December 2026, 14:20 there
const int ZONE = -480;

std::unique_ptr<IssWatch> watchWithPasses() {
  std::unique_ptr<IssWatch> w(new IssWatch());
  parseOrbit(ORBIT, sizeof ORBIT - 1, w->orbit);
  w->search(LAT, LON, START);
  while (!w->more(200)) {}
  w->now = START;
  return w;
}
void clouds(IssWatch &w, int per_cent) { w.cloud_from = START - START % 3600; w.clouds = sizeof w.cloud; memset(w.cloud, per_cent, sizeof w.cloud); }

void place_two(Radar &r) {                                 // two aircraft in view, the first highlighted
  r.count = 2; r.selected = 0; r.set.auto_cycle = false;
  for (int i = 0; i < 2; i++) { snprintf(r.ac[i].hex, sizeof r.ac[i].hex, "a%d", i); r.ac[i].lat = LAT + 0.05 * (i + 1); r.ac[i].lon = LON; }
}

// A radar with everything the station needs around it, whose time can be set.
struct Scene {
  Radar r; Watch watch; Visitors v; std::unique_ptr<IssWatch> w = watchWithPasses(); bool night = false; uint32_t ms = 1000;
  Scene() { r.home_lat = LAT; r.home_lon = LON; r.set.iss = true; clouds(*w, 5); }
  void at(long long t) {
    r.alert[0] = r.alert2[0] = 0; ms += 1000;
    w->tick(r, watch, LAT, LON, t, ZONE, night, ms); v.tick(r, ms, true); w->notice(r);
  }
  void press() { doPress(Press::Short, r, watch, ms); }
  bool live() const { return r.page == (uint8_t)Page::Iss; }
};
}  // namespace

TEST(orbit_agrees_with_the_reference_program) {
  Orbit o;
  CHECK(parseOrbit(ORBIT, sizeof ORBIT - 1, o));
  CHECK_NEAR(o.epoch, 1798379047.012895, 0.001);
  // From Vallado's own code (the sgp4 package): at the epoch, a turn later, 30 hours and 5 days on, and a day before.
  static const struct { double t, km[3]; } REF[] = {
    {1798379047, {3095.9642891932613, 6054.288620503597, -0.07654809153636513}}, {1798384447, {3787.1456866576186, 5556.662530455351, -1017.2802663631737}},
    {1798487047, {-5118.772193567738, -2846.511701441315, 3429.9656246936456}},  {1798811047, {-4169.1217670161595, -5060.437620368322, -1775.2856888817541}},
    {1798292647, {-2792.847023729562, -6181.2783216095695, 326.9644369529479}}};
  for (const auto &ref : REF) {
    double p[3];
    CHECK(orbitAt(o, ref.t, p));
    for (int i = 0; i < 3; i++) CHECK_NEAR(p[i], ref.km[i], 0.01);
  }
}

TEST(damaged_orbit_data_is_refused) {
  Orbit o;
  std::string good(ORBIT);
  const char *bad[] = {"", "No GP data found", "1 25544U\n2 25544\n"};
  for (const char *b : bad) CHECK(!parseOrbit(b, strlen(b), o));
  std::string s = good; s[s.find("51.6325")] = '6';                    // the checksum catches a changed digit
  CHECK(!parseOrbit(s.data(), s.size(), o));
  CHECK(!parseOrbit(good.data(), good.size() - 6, o));                  // cut short
  CHECK(!o.ok);
  double p[3];
  CHECK(!orbitAt(o, 1798379047, p));
  CHECK(parseOrbit(good.data(), good.size(), o));
  CHECK(!orbitAt(o, o.epoch + 86400.0 * 31, p));                        // too old to be worth anything: no answer, not a wild one
}

TEST(orbit_from_the_backup_and_when_to_ask_again) {
  // As wheretheiss.at sent it: no spaces after the name, no line end at the end.
  const char *t = "ISS (ZARYA)\n1 25544U 98067A   26360.66968306  .00005637  00000+0  10664-3 0  9991\n2 25544  51.6322  67.3895 0006565 170.3643 189.7473 15.50007816601598";
  Orbit o;
  double a[3], b[3];
  CHECK(parseOrbit(t, strlen(t), o) && orbitAt(o, 1798553755, a));
  CHECK(parseOrbit(ORBIT, sizeof ORBIT - 1, o) && orbitAt(o, 1798553755, b));
  CHECK(hypot(hypot(a[0] - b[0], a[1] - b[1]), a[2] - b[2]) < 60);      // a day older: within 8 seconds of flight, two days on
  CHECK(orbitAgainIn(200, true) == ISS_ORBIT_EVERY_S);
  CHECK(orbitAgainIn(403, false) == 3 * 3600 && orbitAgainIn(429, false) == 3 * 3600);
  CHECK(orbitAgainIn(-11, false) == 300 && orbitAgainIn(503, false) == 300 && orbitAgainIn(200, false) == 300);
}

TEST(passes_agree_with_heavens_above) {
  // Every visible pass that Heavens-Above listed for this place on 27 December 2026: start and end (local), height, brightness.
  static const struct { int day, from, to; float el, mag; } SEEN[] = {
    {28, 5 * 3600 + 25 * 60 + 50, 5 * 3600 + 28 * 60 + 9, 11, -1.1f},
    {29, 6 * 3600 + 12 * 60 + 32, 6 * 3600 + 18 * 60 + 54, 43, -2.8f},
    {30, 5 * 3600 + 26 * 60 + 6, 5 * 3600 + 30 * 60 + 2, 25, -2.0f},
    {31, 4 * 3600 + 39 * 60 + 52, 4 * 3600 + 40 * 60 + 48, 14, -0.8f},
    {31, 6 * 3600 + 12 * 60 + 47, 6 * 3600 + 18 * 60 + 48, 52, -3.5f},
    {32, 5 * 3600 + 26 * 60 + 36, 5 * 3600 + 30 * 60 + 30, 77, -3.8f}};
  auto w = watchWithPasses();
  CHECK(w->n == 6);
  const long long day28 = 1798444800;                                   // midnight there
  for (int i = 0; i < w->n && i < 6; i++) {
    const IssPass &p = w->pass[i];
    const long long day = day28 + (SEEN[i].day - 28) * 86400LL;
    CHECK_NEAR(p.from - day, SEEN[i].from, 12); CHECK_NEAR(p.to - day, SEEN[i].to, 12);
    CHECK_NEAR(p.best_el, SEEN[i].el, 1); CHECK_NEAR(p.mag, SEEN[i].mag, 0.35);
  }
}

TEST(searching_in_small_pieces_finds_the_same_passes) {
  auto a = watchWithPasses();
  IssWatch b;
  b.orbit = a->orbit; b.search(LAT, LON, START);
  int turns = 0;
  while (!b.more(7)) { CHECK(b.n == 0); turns++; }                      // nothing is shown until it is all done
  CHECK(turns > 20 && b.n == a->n && !b.searching());
  for (int i = 0; i < b.n; i++) CHECK(b.pass[i].from == a->pass[i].from && b.pass[i].to == a->pass[i].to);
  IssWatch none;
  none.search(LAT, LON, START);
  CHECK(none.more(1) && none.n == 0 && !none.next());                   // no orbit: finished at once, with nothing
  b.search(89, 0, START);
  while (!b.more(500)) {}
  CHECK(b.n == 0);                                                      // it never comes near the pole
}

TEST(clouds_are_read_for_the_right_hour) {
  IssWatch w;
  const char *t = "{\"hourly\":{\"time\":[1798416000,1798419600,1798423200,1798426800],\"cloud_cover\":[0,40,100,null]}}";
  CHECK(parseClouds(t, strlen(t), w) && w.clouds == 3);
  CHECK(w.cloudAt(1798416000) == 0 && w.cloudAt(1798419600) == 40 && w.cloudAt(1798419600 + 1800) == 70 && w.cloudAt(1798423200 + 1800) == 100);
  CHECK(w.cloudAt(1798415999) == -1 && w.cloudAt(1798426800) == -1);
  const char *bad[] = {"", "{}", "{\"hourly\":{}}", "{\"hourly\":{\"time\":[],\"cloud_cover\":[]}}", "{\"hourly\":{\"time\":[\"x\"],\"cloud_cover\":[1]}}"};
  for (const char *b : bad) CHECK(!parseClouds(b, strlen(b), w));
  CHECK(w.clouds == 3);                                                 // a bad reply leaves the last good one
}

TEST(iss_notices_come_in_stages) {
  Scene s;
  const IssPass p = s.w->pass[1];                                       // Tuesday 06:12, 42 degrees, bright
  s.at(p.from - 11 * 3600);                                             // 19:12: too early for the evening notice
  CHECK(!s.r.alert[0]);
  s.at(p.from - 10 * 3600);                                             // 20:12
  CHECK(strcmp(s.r.alert, "ISS TOMORROW") == 0 && strstr(s.r.alert2, "06:12") && strstr(s.r.alert2, "likely clear") && s.r.alert_style == 1);
  s.ms += 60 * 60 * 1000; s.at(p.from - 9 * 3600); CHECK(s.r.alert[0]);  // still there an hour later, for whoever walks by
  s.at(p.from - 8 * 3600 - 700); CHECK(!s.r.alert[0]);                  // 22:01: enough for today
  s.at(p.from - 31 * 60); CHECK(!s.r.alert[0]);
  s.at(p.from - 30 * 60);
  CHECK(strcmp(s.r.alert, "ISS IN 30 MIN") == 0 && strncmp(s.r.alert2, "NW ", 3) == 0 && strstr(s.r.alert2, "bright") && !s.live());
  s.at(p.from - 11 * 60); CHECK(!s.live() && strcmp(s.r.alert, "ISS IN 11 MIN") == 0);      // it counts down
  s.at(p.from - 10 * 60); CHECK(s.live());                              // the live view takes over
  CHECK(s.w->tracked == IssWatch::TRACK);
  s.at(p.from + 60); CHECK(s.live() && s.w->at.el > ISS_HORIZON_DEG && s.w->at.sunlit);
  s.at(p.to); CHECK(s.live());
  s.at(p.to + 2); CHECK(!s.live());                                     // and gives the screen back
}

TEST(iss_notice_is_cleared_by_one_press) {
  Scene s;
  const IssPass p = s.w->pass[1];
  place_two(s.r);
  s.at(p.from - 10 * 3600); CHECK(s.r.alert[0] && s.r.notice_up && s.r.selected == 0);
  s.press(); s.at(p.from - 10 * 3600 + 1);
  CHECK(!s.r.alert[0] && s.r.selected == 0);                            // the press went to the notice and nowhere else
  s.press(); CHECK(s.r.selected == 1);                                  // the next does what it always did
  s.at(p.from - 9 * 3600); CHECK(!s.r.alert[0]);                        // cleared is cleared
  s.at(p.from - 29 * 60); CHECK(strcmp(s.r.alert, "ISS IN 29 MIN") == 0);     // but not the one before the pass
  s.press(); s.at(p.from - 28 * 60); CHECK(!s.r.alert[0]);
  s.at(p.from - 600); CHECK(s.live());                                  // nor the live view
  s.press(); s.at(p.from - 590); CHECK(!s.live() && !s.r.alert[0]);     // sent away, and no notice in its place
  {
    Scene d; clouds(*d.w, 50);                                          // doubtful, and cleared: back only if it turns out clear
    d.at(p.from - 10 * 3600); d.press(); d.at(p.from - 10 * 3600 + 5); CHECK(!d.r.alert[0]);
    clouds(*d.w, 60); d.at(p.from - 10 * 3600 + 10); CHECK(!d.r.alert[0]);
    clouds(*d.w, 5); d.at(p.from - 10 * 3600 + 20); CHECK(strstr(d.r.alert2, "likely clear"));
    d.press(); d.at(p.from - 10 * 3600 + 30); CHECK(!d.r.alert[0]);
    clouds(*d.w, 50); d.at(p.from - 10 * 3600 + 40); clouds(*d.w, 5); d.at(p.from - 10 * 3600 + 50); CHECK(!d.r.alert[0]);
  }
  {
    Scene d;                                                            // clouds take it away by themselves
    d.at(p.from - 1700); CHECK(d.r.alert[0]); clouds(*d.w, 95); d.at(p.from - 1690); CHECK(!d.r.alert[0] && !d.r.notice_up);
  }
  {
    Scene d;                                                            // an unusual aircraft has the space for its half minute, then it is back
    d.at(p.from - 1700); d.v.say("MILITARY RCH1", "C17", d.ms, 30000); d.at(p.from - 1690);
    CHECK(strcmp(d.r.alert, "MILITARY RCH1") == 0 && !d.r.notice_up);
    d.ms += 31000; d.at(p.from - 1650); CHECK(strstr(d.r.alert, "ISS IN"));
  }
  {
    Scene d; Aircraft a; snprintf(a.hex, sizeof a.hex, "abc123"); snprintf(a.squawk, sizeof a.squawk, "7700"); a.lat = 40; a.lon = -100; a.alt_ft = 9000;
    d.watch.found(&a, 1); d.at(p.from - 1700); d.press(); CHECK(d.watch.away && !d.r.notice_clear);        // with an emergency on, a press is for that
  }
}

TEST(iss_evening_notice_keeps_the_hours_it_is_given) {
  const IssPass p = watchWithPasses()->pass[1];                         // Tuesday 06:12
  const long long midnight = p.from - (6 * 60 + 12) * 60 - 47;          // near enough, the start of that day
  auto up = [&](int from, int until, int hour, int minute, bool on = true) {
    Scene s; s.r.set.iss_from_min = (int16_t)from; s.r.set.iss_until_min = (int16_t)until; s.r.set.iss_evening = on;
    s.at(midnight + (hour * 60 + minute) * 60 + 30);
    return s.r.alert[0] != 0;
  };
  CHECK(!up(1200, 1320, -5, 59) && up(1200, 1320, -4, 1) && up(1200, 1320, -3, 58) && !up(1200, 1320, -2, 1));   // 20:00 to 22:00, as it comes
  CHECK(up(1080, 1170, -6, 5) && !up(1080, 1170, -5, 35));              // 18:00 to 19:30
  CHECK(!up(1320, 60, -3, 50) && up(1320, 60, -2, 10) && up(1320, 60, 0, 50) && !up(1320, 60, 1, 10));           // 22:00 to 01:00
  CHECK(!up(1200, 1200, -4, 0) && !up(1200, 1320, -3, 0, false));       // no time at all, or turned off
}

TEST(iss_notices_fit_their_box_in_every_font) {
  for (int f = 0; f < FONT_COUNT; f++)
    for (int stage = 0; stage < 2; stage++)
      for (int cloud : {5, 50}) {
        Scene s; clouds(*s.w, cloud);
        s.at(s.w->pass[4].from - (stage ? 1750 : 9 * 3600));             // Thursday, WNW, very bright: the longest words there are
        setFont(f);
        CHECK(s.r.alert[0] && Canvas::textWidth(s.r.alert, 2) <= 196 && Canvas::textWidth(s.r.alert2, 1) <= 196);
      }
  setFont(0);
}

TEST(iss_five_days_go_by_without_a_surprise) {
  // Ten seconds at a time through every pass, day and night, as the radar would.
  for (int cloud : {5, 50, 90}) {
    Scene s; clouds(*s.w, cloud);
    int took = 0, notices = 0;
    bool was_live = false, was_told = false;
    for (long long t = START; t < START + ISS_DAYS * 86400LL; t += 10) {
      s.ms += 9000; s.at(t);
      const bool told = s.r.alert[0] != 0;
      if (s.live()) {
        const IssPass *p = s.w->next();
        CHECK(p && p->from - t <= 600 && t <= p->to && s.w->worthIt(s.r.set, *p));
      }
      took += s.live() && !was_live; notices += told && !was_told;
      was_live = s.live(); was_told = told;
    }
    CHECK(!s.live());
    // Four are worth going out for: Tuesday, Wednesday, Thursday and Friday.
    CHECK(took == (cloud < 30 ? 4 : 0));
    CHECK(notices == (cloud <= 70 ? 8 : 0));                              // the evening before and half an hour before, each once
  }
}

TEST(iss_live_view_keeps_out_of_the_way) {
  const long long from = watchWithPasses()->pass[1].from;
  { Scene s; s.at(from - 300); CHECK(s.live()); setPage(s.r, Page::Radar, s.ms); s.at(from - 200); CHECK(!s.live()); }   // sent away: it stays away
  { Scene s; s.night = true; s.r.set.iss_night = false; s.at(from - 300); CHECK(!s.live() && s.r.alert[0]); }                                        // dimmed: a notice instead
  { Scene s; s.night = true; s.at(from - 300); CHECK(s.live()); }
  { Scene s; s.r.set.iss = false; s.at(from - 300); CHECK(!s.live() && !s.r.alert[0]); }
  { Scene s; s.r.set.iss_show_min = 0; s.r.set.iss_notice_min = 0; s.at(from - 300); CHECK(!s.live() && !s.r.alert[0]); }
  { Scene s; clouds(*s.w, 90); s.at(from - 300); CHECK(!s.live() && !s.r.alert[0]); }                                     // cloudy: not a word
  { Scene s; clouds(*s.w, 50); s.at(from - 300); CHECK(!s.live() && strstr(s.r.alert2, "cloud?")); }                      // doubtful: only a notice
  { Scene s; s.w->cloud_now = 95; s.at(from - 300); CHECK(!s.live() && !s.r.alert[0]); }                                  // the forecast was wrong
  { Scene s; s.w->clouds = 0; s.at(from - 300); CHECK(!s.live() && !s.r.alert[0]); }                                      // no forecast at all
  { Scene s; s.r.set.iss_min_el = 60; s.at(from - 300); CHECK(!s.live() && !s.r.alert[0]); }                              // too low for this user
  { Scene s; const long long low = s.w->pass[0].from; s.at(low - 300); CHECK(!s.live() && !s.r.alert[0]); }               // 11 degrees up
  {                                                                     // an emergency comes first
    Scene s; Aircraft a; snprintf(a.hex, sizeof a.hex, "abc123"); snprintf(a.squawk, sizeof a.squawk, "7700"); a.lat = 40; a.lon = -100; a.alt_ft = 9000;
    s.watch.found(&a, 1); CHECK(s.watch.alerting());
    s.at(from - 300); CHECK(!s.live());
  }
  {                                                                     // the page timer waits for it, and turning it off gives the screen back
    Scene s; s.at(from - 300); s.ms += 60000; s.at(from - 240); pageTick(s.r, s.watch, 10, s.ms); CHECK(s.live());
    s.r.set.iss = false; s.at(from - 230); CHECK(!s.live());
  }
}

TEST(iss_preview_plays_the_best_pass_smoothly_and_puts_things_back) {
  Scene s;
  s.at(START);
  CHECK(s.w->preview(s.ms));
  s.ms -= 1000; s.at(START); CHECK(s.live() && s.w->previewing());                                  // the very same millisecond is no trouble
  const IssPass best = *s.w->next();
  for (int i = 0; i < s.w->n; i++) CHECK(best.best_el >= s.w->pass[i].best_el);
  s.ms += 4000;
  float lx = 0, ly = 0, furthest = 0;
  int still = 0, longest = 0;
  for (int i = 0; i < 40 * 60; i++) {                                                               // at 60 frames a second
    s.ms += 17 - 1000; s.at(START + i / 60);
    float x, y; skyPoint(s.w->at.az, s.w->at.el, x, y);
    const float d = hypotf(x - lx, y - ly) * 116;
    if (i) { if (d > furthest) furthest = d; if (d < 0.001f) still++; else still = 0; if (still > longest) longest = still; }
    lx = x; ly = y;
  }
  CHECK(s.live() && furthest > 0 && furthest < 1 && longest < 3);                                   // no jumps and no waits
  CHECK(s.w->preview(s.ms) && s.w->next()->from == best.from);                                      // again: the same one
  s.ms += 52000; s.at(START + 100); CHECK(!s.live() && !s.w->previewing());
  s.at(START + 101); CHECK(s.w->now == START + 101 && s.w->next()->from == s.w->pass[0].from);      // the real time and passes again
  setPage(s.r, Page::Weather, s.ms); CHECK(s.w->preview(s.ms)); s.at(START + 102); CHECK(s.live());
  s.ms += 52000; s.at(START + 160); CHECK(s.r.page == (uint8_t)Page::Weather);                      // back to the page it was started from
  CHECK(s.w->preview(s.ms)); s.at(START + 170); setPage(s.r, Page::Radar, s.ms); s.at(START + 171);
  CHECK(!s.live() && !s.w->previewing());                                                          // one press ends it
  const long long from = s.w->pass[1].from;
  s.at(from - 300); CHECK(s.live());                                                               // and the real one still comes
  IssWatch none;
  CHECK(!none.preview(1000));
}

TEST(iss_marker_on_the_radar_says_whether_to_look) {
  Scene s;
  PageData d; d.iss = s.w.get(); s.r.pages = &d; s.r.set.sweep = false; s.r.set.iss_show_min = 0;
  auto draw = [&]() { std::vector<uint16_t> px(SCREEN_W * SCREEN_H); Canvas c(px.data(), 0, SCREEN_H); s.r.alert[0] = 0; s.r.draw(c); return px; };
  auto count = [](const std::vector<uint16_t> &a, uint16_t col) { int n = 0; for (uint16_t p : a) n += p == col; return n; };
  const uint16_t yellow = rgb(255, 240, 80), orange = rgb(255, 190, 60), grey = rgb(150, 150, 150);
  const IssPass p = s.w->pass[1];
  s.at(p.from - 3600); CHECK(s.w->at.el < 0); const auto empty = draw();
  s.at(p.best); CHECK(s.w->viewNow() == IssSky::Clear); auto now = draw(); CHECK(count(now, yellow) > 60 && count(now, orange) == 0);
  clouds(*s.w, 50); CHECK(count(draw(), orange) > 60);
  clouds(*s.w, 95); CHECK(count(draw(), grey) > 60 && count(draw(), yellow) == 0);
  clouds(*s.w, 5); s.w->cloud_now = 95; CHECK(count(draw(), grey) > 60); s.w->cloud_now = -1;
  s.at(p.best + 5560); CHECK(s.w->at.el > 0 && s.w->viewNow() == IssSky::Cloudy && count(draw(), grey) > 60);      // the next time round it is day
  s.r.set.iss_marker = false; CHECK(draw() == empty);
  s.r.set.iss_marker = true; s.r.set.iss = false; CHECK(draw() == empty);
  // All the way round and in close, it stays on the glass and is the same in strips.
  s.r.set.iss = true; clouds(*s.w, 5); s.r.clock_min = 754;
  for (float el : {2.0f, 40.0f, 89.5f}) for (int az = 0; az < 360; az += 15) {
    s.w->at.az = (float)az; s.w->at.el = el; s.w->at.km = el > 80 ? 421 : el > 30 ? 640 : 2100; s.w->at.sunlit = true; s.w->at.sun_el = -20;
    const auto px = draw();
    std::vector<uint16_t> strip(SCREEN_W * 40);
    bool same = true;
    for (int y = 0; y < SCREEN_H; y += 40) { Canvas c(strip.data(), y, 40); s.r.draw(c); same &= memcmp(&px[y * SCREEN_W], strip.data(), SCREEN_W * 80) == 0; }
    CHECK(same);
    int outside = 0;
    for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < SCREEN_W; x++) outside += px[y * SCREEN_W + x] && hypotf(x - CENTRE, y - CENTRE) > 174;
    CHECK(outside == 0);
  }
}

TEST(iss_page_draws_the_same_in_strips) {
  Scene s;
  PageData d; d.iss = s.w.get(); d.wx_wanted = true; d.utc_offset_min = ZONE;
  s.r.pages = &d;
  const IssPass p = s.w->pass[1];
  std::vector<std::vector<uint16_t>> seen;
  for (long long t : {START, p.from - 300, p.from + 120}) {
    s.at(t); setPage(s.r, Page::Iss, s.ms);
    std::vector<uint16_t> whole(SCREEN_W * SCREEN_H), strips(SCREEN_W * SCREEN_H), strip(SCREEN_W * 40);
    { Canvas c(whole.data(), 0, SCREEN_H); s.r.draw(c); }
    for (int y = 0; y < SCREEN_H; y += 40) { Canvas c(strip.data(), y, 40); s.r.draw(c); memcpy(&strips[y * SCREEN_W], strip.data(), SCREEN_W * 40 * 2); }
    CHECK(whole == strips);
    int outside = 0;
    for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < SCREEN_W; x++) outside += whole[y * SCREEN_W + x] && hypotf(x - CENTRE, y - CENTRE) > 178;
    CHECK(outside == 0);
    for (const auto &before : seen) CHECK(before != whole);
    seen.push_back(whole);
  }
  float x, y;
  skyPoint(0, 0, x, y); CHECK_NEAR(x, 0, 1e-5); CHECK_NEAR(y, -1, 1e-5);          // north is up, at the edge
  skyPoint(90, 45, x, y); CHECK_NEAR(x, 0.5, 1e-5); CHECK_NEAR(y, 0, 1e-5);       // east is right
}

TEST(iss_passes_as_json) {
  Scene s;
  char b[2000];
  size_t n = issJson(s.r.set, *s.w, b, sizeof b);
  json::Span root = json::parse(b, n), passes, one, v;
  CHECK(n && json::isObject(root) && json::member(root, "passes", passes) && json::isArray(passes));
  const char *it = nullptr;
  int count = 0;
  while (json::element(passes, it, one)) { count++; CHECK(json::member(one, "magnitude", v) && json::member(one, "sky", v)); }
  CHECK(count == 6);
  char tiny[50];
  CHECK(issJson(s.r.set, *s.w, tiny, sizeof tiny) == 0 && !tiny[0]);
}

TEST(iss_settings_are_kept) {
  Config c;
  CHECK(c.set.iss_from_min == 1200 && c.set.iss_until_min == 1320);
  CHECK(!c.set.iss && c.set.iss_night && c.set.iss_min_el == 15 && c.set.iss_notice_min == 30 && c.set.iss_show_min == 10);   // off until asked for
  const char *t = "{\"iss\":true,\"iss_from_min\":1110,\"iss_until_min\":9999,\"iss_min_el\":25,\"iss_notice_min\":45,\"iss_show_min\":0,\"iss_night\":false}";
  CHECK(configFromJson(t, strlen(t), c));
  char b[CONFIG_JSON_MAX];
  size_t n = configToJson(c, b, sizeof b);
  Config d;
  CHECK(n && configFromJson(b, n, d) && d.set.iss && !d.set.iss_night && d.set.iss_min_el == 25 && d.set.iss_notice_min == 45 && d.set.iss_show_min == 0);
  CHECK(d.set.iss_from_min == 1110 && d.set.iss_until_min == 1439);
  Settings s;
  CHECK(nextPage(s, Page::Log) == Page::Radar);
  s.iss = true;
  CHECK(nextPage(s, Page::Log) == Page::Iss && nextPage(s, Page::Iss) == Page::Radar);
}
