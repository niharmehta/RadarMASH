// RadarMASH - open firmware for the GeekMagic Radar 360.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// When the International Space Station can be seen from here, and where to look.
//
// It is only visible when three things are true at once: it is well above the horizon, it is in sunlight, and the sky
// here is dark. That makes most of its passes useless, so each one is worked out:
//   where it is     SGP4, the standard model for the orbit data that is published for every satellite
//   the sun         the Astronomical Almanac's short formula, good to about 0.01 degrees
//   in sunlight     whether it is clear of the Earth's shadow, taken as a cylinder
//   how bright      from its distance and the angle of the sun. The numbers are fitted to Heavens-Above's predictions
// The cloud forecast then says whether there is any point in going outside. Everything here is portable: the caller does
// the web requests and hands the text in.
#pragma once
#include "alert.h"
#include "pages.h"
#include <stddef.h>
#include <stdint.h>

namespace rm {

// The orbit, a few times a week from Space Force tracking. CelesTrak looks for new data every two hours and asks people
// not to ask more often than that; twice a day is plenty here.
constexpr const char *ISS_ORBIT = "https://celestrak.org/NORAD/elements/gp.php?CATNR=25544&FORMAT=TLE";
constexpr int ISS_ORBIT_EVERY_S = 12 * 3600;
// Asked when CelesTrak does not answer. Usually about a day behind, which is a few seconds' difference.
constexpr const char *ISS_ORBIT_BACKUP = "https://api.wheretheiss.at/v1/satellites/25544/tles?format=text";
// How long until the orbit is asked for again. `code` is CelesTrak's HTTP answer, or less than 1 for none.
int orbitAgainIn(int code, bool ok);
// Cloud cover for each hour of the coming week. The position is sent rounded to about a kilometre.
constexpr const char *ISS_CLOUDS =
    "https://api.open-meteo.com/v1/forecast?latitude={lat}&longitude={lon}&hourly=cloud_cover&timeformat=unixtime&forecast_days=6";
constexpr int ISS_CLOUDS_EVERY_S = 3600;

constexpr float ISS_HORIZON_DEG = 10;     // lower than this it is lost in haze and behind houses
constexpr float ISS_DARK_DEG = -4;        // the sun must be at least this far down
constexpr float ISS_FAINT = -1.0f;        // magnitude: a pass that never gets this bright gets no notice (less is brighter)
constexpr int ISS_DAYS = 5;               // how far ahead to look
constexpr int ISS_PASSES = 8;

struct Orbit {
  bool ok = false;
  double epoch = 0;           // unix seconds
  double inc = 0, node = 0, ecc = 0, argp = 0, mo = 0, no = 0, bstar = 0;      // radians, and radians a minute
  // worked out once from those
  double ao, con41, x1mth2, x7thm1, eta, cc1, cc4, cc5, d2, d3, d4, delmo, sinmao, mdot, argpdot, nodedot, nodecf, omgcof, xmcof;
  double t2cof, t3cof, t4cof, t5cof, xlcof, aycof;
  bool simple = false;
};
// Reads a two-line element set, with or without a name line above it. The checksums must be right.
bool parseOrbit(const char *text, size_t len, Orbit &out);
// Where it is at a time, in km from the middle of the Earth. False if the orbit makes no sense by then.
bool orbitAt(const Orbit &o, double unix_s, double km[3]);

// What it looks like from a place on the ground.
struct SkyLook {
  float el = -90, az = 0;     // degrees above the horizon, and clockwise from north
  float km = 0;               // straight-line distance
  float sun_el = 0;
  bool sunlit = false;
  float mag = 9;              // brightness as astronomers count it: -4 is Venus, 0 a bright star
  bool visible() const { return el >= ISS_HORIZON_DEG && sunlit && sun_el < ISS_DARK_DEG; }
};
bool lookAt(const Orbit &o, double lat, double lon, double unix_s, SkyLook &out);

struct IssPass {
  long long from = 0, to = 0;           // when it can be seen, unix seconds
  long long best = 0;                   // when it is highest within that
  float best_el = 0, best_az = 0, from_az = 0, to_az = 0;
  float mag = 9;                        // at its brightest
};
enum class IssSky : uint8_t { Unknown, Clear, Maybe, Cloudy };

struct Settings;
struct IssWatch {
  Orbit orbit;
  IssPass pass[ISS_PASSES];
  int n = 0;
  uint8_t cloud[24 * 7] = {};           // per cent for each hour from cloud_from
  int clouds = 0;
  long long cloud_from = 0;
  bool no_orbit = false;                // it has been asked for, and could not be had
  int cloud_now = -1;                   // what the weather says at the moment, or -1

  long long now = 0;                    // as of the last tick
  int utc_offset_min = 0;
  SkyLook at;                           // where it is now
  // the path of the pass being shown, as points on the sky (see skyPoint)
  static constexpr int TRACK = 48;
  float track_x[TRACK], track_y[TRACK];
  int tracked = 0;
  long long track_for = 0;

  // Look for passes. The work is long on a small processor, so it is done a bit at a time: call search() to begin, then
  // more() until it says it has finished. The list of passes is only replaced at the end.
  void search(double lat, double lon, long long from);
  bool more(int steps);
  bool searching() const { return at_ != 0; }

  int cloudAt(long long when) const;               // per cent, or -1 if there is no forecast for then
  IssSky skyFor(const IssPass &p) const;
  bool worthIt(const Settings &s, const IssPass &p) const;      // high and bright enough to go outside for
  const IssPass *next() const;                     // the pass that is on, or the next one; nullptr if none is known
  bool showing(const Settings &s) const;           // time for the live view of next()?

  // Play the next pass now, in under a minute, to see what the live view is like. False if no pass is known.
  bool preview(uint32_t now_ms);
  bool previewing() const { return try_on_; }
  IssSky viewNow() const;                          // could it be seen at this moment? Cloudy for any reason that it could not

  // Once a frame, after Watch::tick: what notice there should be, and the live view when a good pass is near.
  // An emergency always comes first. `night`: the screen is dimmed, and stays on the radar unless the settings say not to.
  void tick(Radar &r, const Watch &w, double lat, double lon, long long unix_now, int offset_min, bool night, uint32_t now_ms);
  // And after Visitors::tick: puts the notice up, if nothing more pressing has the space.
  void notice(Radar &r) const;

private:
  double lat_ = 0, lon_ = 0;
  long long at_ = 0, end_ = 0;
  IssPass found_[ISS_PASSES];
  int nfound_ = 0;
  long long shown_ = 0;                                         // the pass the live view last came for
  long long cleared_ = 0;                                       // and the last notice that a press cleared: its pass, which one, and the sky then
  uint8_t cleared_kind_ = 0;
  IssSky cleared_sky_ = IssSky::Unknown;
  char line1_[24] = "", line2_[40] = "";
  bool took_ = false;                                           // the live view was our doing, so putting it back is too
  uint32_t looked_ms_ = 0, try_ms_ = 0;
  bool try_on_ = false, try_page_ = false;
  uint8_t try_from_page_ = 0;
  IssPass try_;
  double previewTime(uint32_t now_ms);
  void trackPass(const IssPass &p, double lat, double lon);
};
bool parseClouds(const char *text, size_t len, IssWatch &w);
void skyPoint(float az, float el, float &x, float &y);          // overhead is 0,0 and the horizon 1 away, north up, east right
const char *issBrightness(float mag);                           // "very bright"
const char *compass16(float deg);                               // "NNW"
void drawIss(Canvas &c, const Radar &r, const PageData &d);
// On the radar page: where it is whenever it is above the horizon, in the colours of the list. Yellow, go and look.
void drawIssMarker(Canvas &c, const Radar &r, const IssWatch &w);
// The passes as JSON, for home automation. Returns the length, or 0 if `out` is too small.
size_t issJson(const Settings &s, const IssWatch &w, char *out, size_t n);

}  // namespace rm
