# The space station on your radar

RadarMASH can tell you when the International Space Station (ISS) can be seen from where you are, and show you where to
look. It is off until you turn it on.

<p align="center"><img src="img/iss-pages.png" width="760" alt="The list of passes, the live view counting down to a pass with its path drawn across the sky, and the live view during the pass"></p>

## Why most passes do not count

The station goes round the Earth in about an hour and a half, so it comes above your horizon several times a day. You
can only see a few of those passes, because it has no lights you could see: what you see is sunlight reflected off it.
All of these have to be true at once:

| What is needed | How the radar knows |
|---|---|
| It is at least 10 degrees above your horizon | Worked out from its orbit |
| It is in sunlight, not in the Earth's shadow | Worked out from the orbit and the position of the sun |
| Your sky is dark: the sun is at least 4 degrees below the horizon | Worked out from the date, the time and your position |
| The sky is clear | The cloud forecast for that hour |

That is why the passes you can see come in the hours before sunrise and after sunset. The radar lists the ones that meet
the first three, for the next five days, and the colour of each says whether the clouds are likely to allow it.

## What it shows

**The page** lists the coming passes: day and time, how high the station gets, in which direction it is then, how bright
it will be, and the clouds. Clouds more than two days ahead are marked "so far", because the forecast will change. Press
the radar's button twice to step to it.

**The live view** takes over by itself ten minutes before a good pass in a clear sky, and gives the screen back when it
is over. The circle is the sky: overhead is in the middle, the horizon is at the edge, and north is up. The line is the
path, from the dot to the arrow. During the pass the station moves along it, with its direction, height and distance
underneath. East is on the right, as on a map, so turn yourself to face the right way rather than holding the picture
over your head.

**Notices** come for good passes unless the forecast is cloudy: one the evening before, and one half an hour before that
counts down. Each stays until you press the button once, its time is over, or the sky clouds over. One you have cleared
comes back only if a doubtful sky turns out to be clear.

<p align="center"><img src="img/iss-notices.png" width="560" alt="The notice the evening before a pass, and the one counting down to it"></p>

**The marker** on the radar shows where the station is whenever it is above your horizon, with its distance. It is nearly
always far off the map, so it rides near the edge in the right direction. On the rare pass that crosses the map, it moves
across it.

<p align="center"><img src="img/iss-marker.png" width="760" alt="The marker in yellow, orange and grey"></p>

Emergencies always come first, then the notice for an unusual aircraft, then the station.

## What the colours mean

| Colour | In the list | The marker on the radar |
|---|---|---|
| Yellow | A good pass, with a clear sky | You could see it now: go and look |
| Orange | A good pass, but there may be cloud | It is in the right place, but cloud may hide it |
| Grey | Too low, too faint, cloudy, or no forecast yet | It is up, but daylight, the Earth's shadow, cloud or its height hides it |

Clear means under 30% cloud, "maybe" is 30 to 70%, and cloudy is more than that. In the last hour before a pass, the cloud
there is now counts too, if it is worse than the forecast.

A good pass is one that gets at least as high as you ask for (15 degrees to begin with) and reaches magnitude -1 or
brighter. Magnitude is how astronomers count brightness, and less is brighter:

| On the radar | Magnitude | For comparison |
|---|---|---|
| very bright | -3 or less | Venus is about -4 |
| bright | -2 to -3 | Jupiter at its best |
| fairly bright | -1 to -2 | Sirius, the brightest star |
| faint | more than -1 | Never gets a notice |

## Settings

All of them are on the settings page, under **Space station**.

| Setting | Name | Default | What it does |
|---|---|---|---|
| ISS passes | `iss` | off | Everything here |
| On the radar | `iss_marker` | on | The marker |
| At least | `iss_min_el` | 15 | How high a pass must get to count as good, 10 to 80 degrees |
| Notice | `iss_notice_min` | 30 | Minutes before, 0 to 120. 0: none |
| Live view | `iss_show_min` | 10 | Minutes before, 0 to 60. 0: never by itself |
| Evening before | `iss_evening` | on | The notice the evening before |
| from, to | `iss_from_min`, `iss_until_min` | 1200, 1320 | When it is up, in minutes after midnight: 20:00 to 22:00. It may run past midnight |
| At night | `iss_night` | on | Lets the live view take over while the screen is dimmed, which is when most passes are |

It needs your position, and the clock.

## Controlling it from elsewhere

The names above work in one-line requests, like the [rest of the remote control](../README.md#remote-control):

    http://radarmash.local/api/do?iss=on                  turn it on (off, toggle)
    http://radarmash.local/api/do?page=iss                show the page
    http://radarmash.local/api/do?iss=preview             play the best coming pass now, in under a minute
    http://radarmash.local/api/do?press=short             the button: clears a notice, or stops the preview
    http://radarmash.local/api/do?iss_marker=off          any of the switches: on, off or toggle
    http://radarmash.local/api/do?iss_min_el=25&iss_notice_min=45

`GET /api/iss` gives the passes as JSON. The radar can only show things on its own screen, so this is the way to get an
alert on a phone from a home automation system:

    {"on":true,"orbit_age_h":8,"passes":[
      {"from":1798553552,"to":1798553934,"best":1798553744,"height":43,"look":"NW","toward":"ESE",
       "magnitude":-3.0,"cloud":10,"sky":"clear","worth_it":true}]}

| Field | Meaning |
|---|---|
| `from`, `to`, `best` | When it can be seen, and when it is highest: seconds since 1970, UTC |
| `height` | Degrees above the horizon at its highest |
| `look`, `toward` | Where it appears, and where it goes out of sight |
| `cloud` | Per cent, or -1 if there is no forecast |
| `sky` | `clear`, `maybe`, `cloudy` or `unknown` |
| `worth_it` | High and bright enough. It says nothing about the clouds, so look at `sky` as well |

With a control key set, these need it like everything else.

## How it works

1. **The orbit.** [CelesTrak](https://celestrak.org) publishes it as two lines of numbers. The radar asks twice a day and
   keeps the answer across restarts. If CelesTrak does not answer, it tries again after five
   minutes, or after three hours if it was refused. If it has no orbit at all meanwhile, it asks
   [Where the ISS at?](https://wheretheiss.at).
2. **Where it will be.** SGP4, the standard model for this kind of orbit data, gives its position at any moment.
3. **What it looks like from here.** The direction, height and distance come from geometry, allowing for the Earth not
   being quite round. The sun's position comes from the Astronomical Almanac's short formula. The Earth's shadow is taken
   as a cylinder, which can put the moment it fades out by a few seconds.
4. **How bright.** From its distance and the angle of the sun. The numbers are fitted to Heavens-Above's predictions, so
   they are an estimate. They leave out haze near the horizon.
5. **The clouds.** [Open-Meteo](https://open-meteo.com) gives the cloud cover for each hour, asked for once an hour. A
   pass between two hours gets part of each.

Finding five days of passes took 6 to 11 seconds of work on a Radar 360, which has no hardware for this kind of
arithmetic. It is done in small pieces between updates of the aircraft, at the start and then every six hours, and the
frame rate dips while it runs.

**What is sent.** The orbit services are not told where you are. Open-Meteo gets your position rounded to about a
kilometre, as it already does for the weather.

## How far to trust it

Checked on 27 December 2026:

- The orbit model gives the same positions as the reference program, to within 10 metres.
- Every pass that [Heavens-Above](https://www.heavens-above.com) listed for the period was found, for Los Angeles, London
  and Sydney. Times agreed within 12 seconds, heights within 1 degree and brightness within 0.35 magnitudes.
- Against NASA's own trajectory for the station, the orbit data was 34 to 55 km out over the next five days. That is 4 to 7
  seconds of flight.

What it cannot know:

- **Clouds are the weakest part.** The forecast is for the whole area, not the piece of sky you are looking at, and it can
  change completely in a couple of hours.
- **Hills, trees and buildings.** Raise "At least" if yours are high.
- **A change of orbit.** When the station fires its engines, predictions are off until new orbit data comes out.

It has not been compared with a pass watched outdoors yet.

## If there are no passes

| The page says | What to do |
|---|---|
| set your position first | Set it on the settings page |
| getting the orbit | Wait a minute: it needs Wi-Fi and the time |
| no orbit yet, will try again | Neither service answered. It tries again by itself |
| none in the next few days | Nothing is wrong. There can be a week or more without a pass in a dark sky |

`/api/status` has more: `orbit_code` is CelesTrak's last answer (200 is good, 0 means it has not been asked since the
restart, and below 0 is no answer), `iss_passes` is how many passes are known, and `iss_calc_ms` is how long the search
took.

## For developers

| File | What is in it |
|---|---|
| `core/iss.h`, `core/iss.cpp` | The orbit, the sun, the passes, the notices and the drawing. No hardware dependencies |
| `tests/test_iss.cpp` | Tests, including the comparison with Heavens-Above and five simulated days |
| `firmware/src/main.cpp` | Fetches the orbit and the clouds, and does the search in pieces (`lookupIss`, `searchIss`) |
| `sim/live.cpp` | The same for the simulator |

The simulator can pretend it is another time, which is the easy way to see a pass. The time is in seconds since 1970, and
has to be within a few days of now, because the orbit is today's. `/api/iss` lists times to choose from:

    sim/radarmash-sim --home 34.05,-118.24 --at 1798553400

For a still picture that is the same every time, give it a file with the two lines of the orbit, the cloud and the time
zone:

    sim/radarmash-sim --shot sky.bmp --page iss --home 34.05,-118.24 --zone -480 --orbit iss.txt --clouds 10 --at 1798553745
