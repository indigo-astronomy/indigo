# Serial commands

NYX mounts are controlled with LX200-style text commands. Firmware v2 works with ASCOM drivers, INDI,
SkySafari, N.I.N.A., PHD2 and the NYX Hand Controller. This lists every command firmware 2 knows.

The code is in `src/commands/`, one file per group below; framing and checksums are in `src/comms/link.cpp`.

## Connections

| Where | How |
|---|---|
| USB | 115200 baud, 8N1 (the NYX-101 has a USB serial chip; the S3 boards are USB devices, the baud rate doesn't matter there) |
| WiFi or Ethernet | TCP port 9998 or 9997. Up to six connections at once, on both ports together; each works like a cable of its own. When all six are taken, a new connection replaces the one that has been silent the longest |
| Bluetooth LE | All models, when switched on with `:WHB:E#` or on the dashboard (off on a new mount). The Nordic UART service: service `6E400001-B5A3-F393-E0A9-E50E24DCCA9E`, the program writes commands to `6E400002-...` and gets the answers as notifications from `6E400003-...`. It advertises as the model and the unit id of `:GVU#`: `NYX88_d6a5d8`, `NYX101_...`, `NYX101Pro_...`, `NYX120_...`. One program at a time, no pairing. Firmware 1 had it off on the NYX-101 |
| ST4 socket | a Smart Hand Controller sends the same commands over the four wires |
| Finding the mount | Every 1.5 s it broadcasts on UDP port 9000, one packet for each address it has (Ethernet, the WiFi network it joined, its access point), each to the network of that address: `PEG_NYX:NYXD6A5D8A:192.168.1.20:B:WIFI` = unit id (`A` at the end on a NYX-101 and NYX-101Pro), address, board revision letter, interface `ETH`, `WIFI` or `AP`. Firmware 1 sent one packet, without the interface. An Alpaca client that sends `alpacadiscovery1` to UDP port 32227 gets `{"AlpacaPort": 80}`. mDNS: the model's name, e.g. `NYX120.local`, with the web server as `_http._tcp`; each interface answers with its own address, but while Ethernet has an address on the same network as WiFi, only Ethernet answers |

Every connection has its own `:GE#` memory. The mount handles one command at a time, in the order they
arrive.

## Format

A command starts with `:` and ends with `#`: `:GR#`. Spaces, CR and LF between commands are ignored.

There are three kinds of reply:

| Kind | Example | Notes |
|---|---|---|
| text | `:GR#` → `12:34:56#` | ends with `#` |
| number | `:Sr12:00:00#` → `1` | `1` = done, `0` = refused or wrong, without `#` |
| none | `:Mw#` | nothing comes back |

The mount sends CR LF after most replies; programs can ignore them. A command the mount doesn't know answers
`0`. `:GE#` then says why (see the end of this page).

**Checksum.** A command may start with `;` instead of `:`, and carry a checksum and a sequence character
before the `#`: `;GR` + two hex digits + one character + `#`. The checksum is the sum of the characters
after `;` and before the checksum, modulo 256, in upper case hex. The reply carries its own checksum and the
same sequence character: `12:34:56` + checksum + sequence + `#`. A wrong checksum answers `0CK_FAIL`.

**ACK.** The single byte 0x06, without `:` or `#`, answers `P` on an equatorial mount and `A` on an alt/az
mount.

**Formats in this list**

| Written | Means | Example |
|---|---|---|
| `HH:MM:SS` | hours, minutes, seconds | `05:35:17` |
| `HH:MM.T` | hours, minutes, tenths of a minute | `05:35.3` |
| `sDD*MM:SS` | sign, degrees, minutes, seconds. `*` may also be `:` or the degree sign 0xDF; the second separator may be `'` | `-05*23:28` |
| `DDD*MM:SS` | three digit degrees, no sign | `145*30:00` |
| `H` | in a reply: more decimals. `HH:MM:SS.SSSS` and `sDD*MM:SS.SSS` | |

Where a command takes `HH:MM:SS`, `HH:MM:SS.SSSS` works too; `sDD*MM` and `sDD*MM.M` work where it takes
`sDD*MM:SS`.

## Status

| Command | Reply | What |
|---|---|---|
| `:GU#` | letters + 3 digits, `#` | the state of the mount in one reply, see below |
| `:Gu#` | 9 bytes, `#` | the same as bits, see below |
| `:Gm#` | `E`, `W` or `N`, `#` | side of the pier; `N` = none (at home) |
| `:GW#` | 3 letters, `#` | `G` equatorial / `A` alt/az; `N` tracking / `T` not tracking; `P` parked, `H` at home, `1` aligned, `0` none of these |
| `:GE#` | 2 digits, `#` | why the last command of this connection failed, see the end. Reading it clears it |

**`:GU#` letters.** Each letter is there when its condition is true:

| Letter | Means |
|---|---|
| `n` | not tracking |
| `N` | no goto running |
| `p` `I` `P` `F` | not parked, parking, parked, park failed (always one of them) |
| `H` | at home |
| `h` | finding home |
| `B` | goes home by itself after switching on (`:hA1#`) |
| `G` | a guide pulse is running |
| `g` | moved by the arrow keys, a pulse, spiral or limb tour |
| `r` `rs` `t` `ts` | tracking corrects for refraction (`r`) or refraction and the pointing model (`t`); with `s`, in RA only |
| `(` `O` `k` | tracking rate lunar, solar or King, when it corrects for nothing |
| `z` | the beeper is on |
| `a` | automatic meridian flip is on |
| `E` / `A` | equatorial / alt/az |
| `T` `W` `o` | east of the pier, west of the pier, none |

Then three characters: the pulse guide rate (0 to 2, see `:R0#`), the arrow key rate (0 to 9), and the
error code below. Example: `nNpHrszEo169#` = not tracking, no goto, not parked, at home, corrects for
refraction in RA only, beeper on, equatorial, no side of the pier, pulse rate 1, arrow key rate 6, error 9
(the date and time aren't set).

**Error code** (the last character of `:GU#`, `'0'` + the number):

| Code | Means |
|---|---|
| 0 | none |
| 1 | motor driver fault |
| 2 | below the horizon limit (alt/az: below the lowest altitude) |
| 3 | an end switch is pressed |
| 4 | the custom RA limit (`:Sc1#`), or the Dec axis limit |
| 5, 6 | the RA/azimuth axis limit (6 on equatorial mounts) |
| 7 | the meridian limit |
| 8 | above the overhead limit |
| 9 | the date and time aren't set |
| `?` (15) | the settings memory doesn't answer |

**`:Gu#`** has the same information as bits. Every byte has its top bit (0x80) set, so none is 0 or `#`:

| Byte | Bits |
|---|---|
| 0 | 0x01 not tracking, 0x02 no goto, 0x08 pulse running; tracking correction 0x10 refraction RA only, 0x50 refraction both axes, 0x20 model RA only, 0x60 model both axes |
| 1 | 0x01 lunar, 0x02 solar, 0x03 King; 0x08 moving by arrow keys |
| 2 | 0x01 at home, 0x04 pause at home on a flip, 0x08 beeper on, 0x10 automatic flip, 0x20 finding home, 0x40 home after switching on |
| 3 | 0x01 equatorial, 0x08 alt/az; 0x10 no side, 0x20 east, 0x40 west |
| 4 | 0 |
| 5 | park state: 0 not parked, 1 parking, 2 parked, 3 park failed |
| 6 | pulse guide rate |
| 7 | arrow key rate |
| 8 | error code |

## Position

| Command | Reply | What |
|---|---|---|
| `:GR#` `:GRH#` | `HH:MM:SS#` | right ascension the mount points at |
| `:GD#` `:GDH#` | `sDD*MM:SS#` | declination |
| `:GA#` `:GAH#` | `sDD*MM:SS#` | altitude |
| `:GZ#` `:GZH#` | `DDD*MM:SS#` | azimuth |
| `:GX40#` `:GX41#` | `sDDD*MM:SS#` | angle of axis 1 / axis 2 |
| `:GX42#` `:GX43#` | `n.nnnnnn#` | the same in decimal degrees |
| `:GX94#` | `n:n#` | motor steps of both axes, counted from home |

`a` or `e` instead of `H` (`:GRa#`) also gives more decimals, for old programs.

## Target, goto and sync

| Command | Reply | What |
|---|---|---|
| `:SrHH:MM:SS#` | 1 / 0 | target right ascension; `HH:MM.T` works too |
| `:SdsDD*MM:SS#` | 1 / 0 | target declination |
| `:SasDD*MM:SS#` | 1 / 0 | target altitude, for `:MA#` |
| `:SzDDD*MM:SS#` | 1 / 0 | target azimuth, for `:MA#` |
| `:Gr#` `:GrH#` | `HH:MM:SS#` | target right ascension |
| `:Gd#` `:GdH#` | `sDD*MM:SS#` | target declination |
| `:Gal#` `:GaH#` | `sDD*MM:SS#` | target altitude |
| `:Gz#` `:GzH#` | `DDD*MM:SS#` | target azimuth |
| `:MS#` | digit, `#` | goto the target and track it, also when tracking was off; see the results below |
| `:MA#` | digit, `#` | goto the target altitude and azimuth |
| `:MN#` | digit, `#` | the same place from the other side of the pier (equatorial) |
| `:MNe#` `:MNw#` | digit, `#` | the same place from the east / west side of the pier |
| `:MP#` | digit, `#` | polar alignment: goto the same star again without the polar error the model has measured; then centre it with the tripod's screws. The model without the polar error is saved at once. `9` when no alignment has measured a polar error |
| `:MD#` | `0`, `1` or `2`, `#` | which side of the pier a goto to the target would end on: 0 east, 1 west, 2 unknown or not reachable |
| `:CS#` | 1 / 0 | sync: the mount points at the target now. During an alignment it adds the star |
| `:CM#` | `N/A#` or `En#` | the same, with a text reply; `n` is a goto result digit |
| `:D#` | `0x7F #` or `#` | a bar while a goto runs, otherwise nothing |
| `:Q#` | none | stops everything: goto, arrow keys, spiral, limb tour |

**Goto results** (`:MS#`, `:MA#`, `:MN#`, `:MP#`):

| Digit | Means |
|---|---|
| 0 | started |
| 1 | below the horizon |
| 2 | above the overhead limit |
| 3 | standby: motors off, or the date and time aren't set |
| 4 | parked |
| 5 | a goto is already running |
| 6 | outside the limits |
| 7 | hardware fault |
| 8 | already moving |
| 9 | something else |

**Goto speed and meridian flip**

| Command | Reply | What |
|---|---|---|
| `:GX97#` | `n.n#` | goto speed, degrees/s |
| `:GX93#` | `n.nnn#` | normal goto speed as microseconds per step |
| `:GX99#` | `n.nnn#` | fastest possible, microseconds per step |
| `:SX92,n.n#` | 1 / 0 | goto speed as microseconds per step; between half and twice the normal speed. Not while moving. Saved |
| `:SX93,n#` | none | goto speed: 1 = 200%, 2 = 150%, 3 = 100%, 4 = 67%, 5 = 50% of normal |
| `:GX95#` | `0` or `1`, `#` | automatic meridian flip |
| `:SX95,n#` | 1 / 0 | automatic meridian flip off (0) or on (1); equatorial. Saved |
| `:GX96#` | letter, `#` | preferred side of the pier |
| `:SX96,x#` | 1 / 0 | preferred side: `E` east, `W` west, `B` best (stay on the side it is on), `A` automatic (by the hour angle) |
| `:SX98,n#` | 1 / 0 | pause at home during a flip: accepted for old programs; a NYX doesn't pause |
| `:SX99,1#` | 1 / 0 | continue after that pause: accepted |

## Moving by hand and guiding

| Command | Reply | What |
|---|---|---|
| `:Mn#` `:Ms#` `:Me#` `:Mw#` | none | move north / south / east / west at the selected rate, until stopped |
| `:Qn#` `:Qs#` `:Qe#` `:Qw#` | none | stop that axis (north and south both stop Dec) |
| `:Q#` | none | stop everything |
| `:Mgdnnnn#` | none | guide pulse: `d` = `n`, `s`, `e` or `w`, `nnnn` = milliseconds. `:Mgn500#` |
| `:MGdnnnn#` | 1 / 0 | the same, with a reply |
| `:Mp#` | none | spiral search, to find an object near the centre; sent again, stops it |
| `:Mc#` | 1 / 0 | solar limb tour: switches to solar tracking, then out to the sun's edge (16′), around it once a minute; sent again, back to the centre; once more, stops on the way. An automatic meridian flip ends it |
| `:Mcn#` | 1 / 0 | the same with a radius of `n` arc-seconds, 60 to 3600 |
| `:R0#` .. `:R9#` | none | rate for the arrow keys: 0 = 0.25×, 1 = 0.5×, 2 = 1×, 3 = 2×, 4 = 4×, 5 = 8×, 6 = 20×, 7 = 48× sidereal, 8 = half the goto speed, 9 = goto speed. 0 to 2 also set the pulse guide rate |
| `:RG#` `:RC#` `:RM#` `:RF#` `:RS#` | none | the same by name: guide 1×, centre 4×, find 8×, fast 20×, slew = half the goto speed |
| `:RAn.n#` `:REn.n#` | none | any rate for RA / Dec in degrees/s, used by the next move instead of tracking |
| `:GX90#` | `n.nn#` | pulse guide rate, × sidereal |
| `:GX91#` `:GX92#` | `n.nn#` | rate of the RA / Dec arrow keys, degrees/s |

A move or pulse also stops a goto. Rates up to 2× are added to tracking, so the stars stay put when the key
is let go; faster ones replace it.

## Tracking

| Command | Reply | What |
|---|---|---|
| `:Te#` | 1 / 0 | tracking on |
| `:Td#` | 1 / 0 | tracking off |
| `:TQ#` `:TS#` `:TL#` `:TK#` | none | rate: sidereal, solar, lunar, King |
| `:STn.n#` | 1 / 0 | rate in Hz, 30 to 90 (60 = solar, 60.164 = sidereal); 0 = off |
| `:GT#` | `n.nnnnn#` | rate in Hz; 0 when not tracking |
| `:T+#` `:T-#` | none | sidereal clock 0.02 Hz faster / slower |
| `:TR#` | none | sidereal clock back to normal |
| `:Tn#` | 1 / 0 | correct for nothing |
| `:Tr#` | 1 / 0 | correct for refraction |
| `:To#` | 1 / 0 | correct for refraction and the pointing model |
| `:T1#` `:T2#` | 1 / 0 | correct in RA only / in both axes (alt/az mounts always use both). Saved |
| `:GXTR#` `:GXTD#` | `n.nnnnnnnn#` | extra movement in RA / Dec, arc-seconds per sidereal second (for comets) |
| `:SXTR,n.n#` `:SXTD,n.n#` | 1 / 0 | set it, -1800 to 1800 |

### Periodic error correction (PEC)

RA only, learnt from an autoguider: its pulses or its ST4 corrections at a slow rate. Off by default. When it is on,
the mount notes the corrections, together with where the wave generator of the harmonic drive is. After one turn of
it (853 s at sidereal rate, two of the 427 s waves that are the largest error) it works out the error, keeps what
clearly stands out from the noise, and from then on adds it to RA tracking. It goes on learning while guiding and
corrects half of what it still finds every turn. The curve and the switch are kept over a restart; the curve is
forgotten when the site moves to the other hemisphere. The wave generator's angle comes from the RA motor's step
count, so after the mount was turned by hand with the power off, find home first.

| Command | Reply | What |
|---|---|---|
| `:$QZ?#` | `I#` `R#` `p#` `P#` | off (firmware 1 always answered `I`), on and learning, learnt but not correcting now (not tracking, or during a goto), correcting |
| `:$QZD#` | `s,t,n,a,c,e,s:h,...#` | diagnostics: the state as above, turns learnt, percent of the turn being noted now, angle of the wave generator (degrees), correction added to RA now (arc-seconds per second), scatter of the guider's corrections at the last fit (arc-seconds), then for each harmonic its period (s) and size (arc-seconds, half of peak to peak). E.g. `P,3,45,123.4,+0.021,0.38,853:3.1,427:9.7,284:0.0,213:0.0,85:1.5,43:0.0#` |
| `:$QZ+#` | none | on, saved |
| `:$QZ-#` | none | off, saved. The curve is kept |
| `:$QZZ#` | none | forgets the curve, starts learning again |

## Park

| Command | Reply | What |
|---|---|---|
| `:hP#` | 1 / 0 | goto the park position; the motors switch off there |
| `:hR#` | 1 / 0 | unpark: needs the date and time; tracking starts |
| `:hQ#` | 1 / 0 | the park position is where the mount points now. Saved |
| `:h1#` | 1 / 0 | factory use: both motors to step 0 |

## Home

| Command | Reply | What |
|---|---|---|
| `:hC#` | none | find home: with switches it searches them (NYX-88, NYX-101Pro, NYX-120), otherwise it goes to where home is |
| `:hF#` | none | the mount is at home now (set by hand); the motors switch off |
| `:h?#` | `s,n,n#` | `s` = 1 when it has home switches, then the two offsets |
| `:hC1,n#` `:hC2,n#` | none | distance from the switch of axis 1 / 2 to home, arc-seconds, ±648000 |
| `:hC1,R#` `:hC2,R#` | none | that switch works the other way round |
| `:hA1#` `:hA0#` | none | go home by itself after switching on, or not |

## Limits

| Command | Reply | What |
|---|---|---|
| `:Gh#` | `sDD*#` | horizon limit, degrees |
| `:ShsDD#` | 1 / 0 | horizon limit, -30 to 30. Saved |
| `:Go#` | `DD*#` | overhead limit |
| `:SoDD#` | 1 / 0 | overhead limit, 60 to 90 (alt/az mounts at most 87). Saved |
| `:GXE9#` `:GXEA#` | `n#` | how far it may track past the meridian, minutes of time; east / west of the pier |
| `:SXE9,n#` `:SXEA,n#` | 1 / 0 | set it. Saved |
| `:GXEe#` `:GXEw#` | `n#` | mechanical range of axis 1, degrees: minimum / maximum |
| `:GXEB#` | `n#` | maximum of axis 1 in hours |
| `:GXEC#` `:GXED#` | `n#` | mechanical range of axis 2: minimum / maximum |
| `:Sc1#` | 1 / 0 | custom RA limit: on the side of home the axis is on, it must not go further out than where it is now. Saved |
| `:Sc0#` | 1 / 0 | forget the custom limit |
| `:Sc#` | `n:n#` | the custom limits, motor steps; 0 = none |
| `:GX9L#` | `0` or `1`, `#` | the end switch of axis 1 is pressed (NYX-101) |
| `:GX9X#` | `1#` | ignore the end switch until the next restart |

## Date, time and place

LX200 style: longitude positive **west**, and the UTC offset is what has to be added to local time to get
UTC (UTC+2 is `-02`).

| Command | Reply | What |
|---|---|---|
| `:SCMM/DD/YY#` | 1 / 0 | local date; `MM/DD/YYYY` works too, but firmware 1 (seen on 1.32.1) then shows 2026 as 2020 |
| `:SLHH:MM:SS#` | 1 / 0 | local time |
| `:SGsHH:MM#` | 1 / 0 | UTC offset; `sHH` and `sHH.H` work too; minutes 00, 30 or 45. Saved |
| `:SUs.s#` | 1 / 0 | UT1 - UTC in seconds, ±0.9 |
| `:GC#` | `MM/DD/YY#` | local date |
| `:GL#` `:GLH#` | `HH:MM:SS#` | local time, 24 hours |
| `:Ga#` | `HH:MM:SS#` | local time, 12 hours |
| `:Gc#` | `24#` | the clock format |
| `:GG#` | `sHH:MM#` | UTC offset |
| `:GS#` `:GSH#` | `HH:MM:SS#` | local sidereal time |
| `:GX80#` | `HH:MM:SS#` | UT1 time |
| `:GX81#` | `MM/DD/YY#` | UT1 date |
| `:GX89#` | `0` / `1` | **0** = date and time are set, 1 = not yet |
| `:StsDD*MM:SS#` | 1 / 0 | latitude. Saved |
| `:SgsDDD*MM:SS#` | 1 / 0 | longitude, west positive. Saved |
| `:Svn.n#` | 1 / 0 | elevation in metres, -100 to 20000. Saved |
| `:Gt#` `:GtH#` | `sDD*MM#` | latitude |
| `:Gg#` `:GgH#` | `sDDD*MM#` | longitude |
| `:Gv#` | `n.n#` | elevation |
| `:SMname#` .. `:SPname#` | 1 / 0 | name of the site, at most 15 characters |
| `:GM#` .. `:GP#` | `name#` | name of the site, `None` without one |
| `:W0#` .. `:W3#` | none | select a site: accepted, there is one site |
| `:W?#` | `0#` | the selected site |

## Alignment and pointing model

| Command | Reply | What |
|---|---|---|
| `:A1#` .. `:A9#` | 1 / 0 | start an alignment on this many stars. A mount with home switches finds home first; without them it must be at home. Then for each star: goto, centre it, `:A+#` |
| `:A+#` | 1 / 0 | the star of the last goto is centred now |
| `:A?#` | 3 digits, `#` | most stars possible, the star that is next, the number of stars |
| `:AW#` | 1 / 0 | save the model |
| `:AZ#` | 1 / 0 | forget the model (the saved one comes back after a restart) |
| `:GX00#` .. `:GX08#` | `n#` | the model's terms, arc-seconds: index axis 1, index axis 2, polar altitude, polar azimuth, cone, axis non-perpendicularity, axis flexure (`06` alt/az, `07` equatorial), tube flexure |
| `:GX0a#` .. `:GX0d#` | `n#` | two more: phase (degrees) and size (arc-seconds) of the first and second wave |
| `:SX0n,n#` | 1 / 0 | set a term the same way |
| `:GX09#` | `n#` | stars in the model; starts the list below from the first star |
| `:GX0A#` .. `:GX0E#` | | one star of the list: where it really is (`A` hour angle or RA, `B` Dec), where the mount believed it was pointing (`C`, `D`), and the side of the pier (`E`: `1` east, `-1` west; then on to the next star) |
| `:SX09,0#` | 1 / 0 | forget the model and start sending stars, at most 9. Send it before the first goto. See [star-alignment.md](star-alignment.md#sending-the-stars-with-sx0a). New programs: rather use `:A6#` with `:CM#`, which needs only RA and Dec, [see there](star-alignment.md#plate-solved-stars-from-a-program) |
| `:SX0A,HH:MM:SS#` | 1 / 0 | where the star really is (plate-solved): hour angle on an equatorial mount, 0 to 24 h, no sign; right ascension on an alt/az mount |
| `:SX0B,sDD*MM:SS#` | 1 / 0 | the same, declination |
| `:SX0C,HH:MM:SS#` `:SX0D,sDD*MM:SS#` | 1 / 0 | where the mount believed it was pointing (the target of the goto), the same way |
| `:SX0E,n#` | 1 / 0 | side of the pier, then on to the next star: `1` east, `-1` west. Always `1` on an alt/az mount. Stars after the 9th are ignored, the reply is still `1` |
| `:SX09,1#` | 1 / 0 | work the model out from the stars sent. One star answers `1` too, but gives no model |
| `:SX09,2#` | 1 / 0 | use the terms as they were set |

## Motors and drivers

| Command | Reply | What |
|---|---|---|
| `:GXU1#` `:GXU2#` | `ST,OA,OB,GA,GB,OT,,GF,n#` | driver status of axis 1 / 2: standstill, open load A/B, short to ground A/B, over temperature, fault, then the StallGuard value. Empty fields are false |
| `:GXE4#` `:GXE5#` | `n#` | steps per degree, axis 1 / 2 |
| `:GXE6#` | `n.nnnnnn#` | steps per sidereal second, axis 1 |
| `:GXF3#` `:GXF4#` | `n.nnnnnn#` | step rate now, steps/s, axis 1 / 2 |
| `:%BR#` `:%BD#` | `n#` | backlash of RA / Dec, arc-seconds |
| `:$BRn#` `:$BDn#` | 1 / 0 | set it, 0 to 3600. Saved |
| `:SX91,U#` `:SX91,L#` | `1#` | release / lock the brake, until the motors are switched on or off |
| `:GXEM#` | `n#` | mount type: 1 equatorial, 3 alt/az |
| `:SXEM,n#` | 1 / 0 | mount type for the next start: 0 or 1 equatorial, 3 alt/az. Saved |
| `:GXA0#` `:GXA1#` `:GXA2#` | 0 | refused: the motor settings belong to the board and can't be changed |
| `:XT1#` `:XT2#` | `hstrt,hend,chm,sync,pwmGrad#` | chopper tuning of the driver of axis 1 / 2, see `tools/tune_motor.py` |
| `:XT1,n,n,n,n,n#` `:XT2,n,n,n,n,n#` | 1 / 0 | change it until the next start: hstrt 0 to 7, hend 0 to 15, chm 0 or 1, sync 0 to 15, pwmGrad 0 to 15. With chm 0, hstrt + hend 18 at most |
| `:XH1#` `:XH2#` | `holdWait,holdFade#` | after the motor of axis 1 / 2 stops: the wait before the current goes down to hold, then the time per step down to it. Both in about 22 ms |
| `:XH1,n,n#` `:XH2,n,n#` | 1 / 0 | change them until the next start: holdWait 0 to 255, holdFade 0 to 15 (0 = at once) |

## Sensors

| Command | Reply | What |
|---|---|---|
| `:GX9A#` | `n.n#` | temperature, °C |
| `:GX9B#` | `n.n#` | air pressure, mbar (NYX-101) |
| `:GX9C#` | `n.n#` | altitude from the air pressure, metres (NYX-101) |
| `:GX9T#` | `n.nn#` | temperature of the tilt sensor |
| `:GX9D#` | `pitch:roll#` | tilt of the mount, degrees |
| `:GX9G#` | `pitch:roll#` | the offsets that make it level |
| `:SX9P,#` `:SX9R,#` | 1 / 0 | the mount is level now: pitch / roll. Saved. The NYX-101 takes the average of the last 2 seconds if the tilt was being read, so keep the mount still for 2 seconds before |
| `:GX9E#` | `n.n#` | compass heading from magnetic north, 0.0 to 359.9 (NYX-101). `0` without `#` when the sensor doesn't answer |
| `:GX9M#` | `n,n,n,n,n,n#` | what the sensor measures, in the axes of the chip: up in milli-g, then the magnetic field in milligauss (NYX-101) |
| `:GX9K#` | `n,n,n,n,n,n,n#` | calibration of the compass (NYX-101): running (0 or 1), readings so far, twelfths of a turn seen; then whether a calibration is saved (0 or 1) and the field of the mount itself, x, y, z in milligauss |
| `:SX9K,1#` | 1 / 0 | start calibrating. Then turn the whole mount once around, slowly. Stops by itself after 5 minutes |
| `:SX9K,2#` | 1 / 0 | use what was measured. Saved. `0` when less than 11 twelfths were seen or the readings don't fit: turn on and try again |
| `:SX9K,0#` `:SX9K,3#` | 1 / 0 | cancel calibrating / forget the saved calibration |
| `:GX9I#` | `0` or `1`, `#` | somebody has bumped the mount while it wasn't slewing (NYX-88) |
| `:GX9S:1#` `:GX9S:0#` | `0` or `1`, `#` | self test of the tilt sensor on / off |
| `:GX9N#` | `n,hhhhhh#` | the settings memory, asked from the chip itself: size in bytes and Device ID. `32768,00A510` on a NYX-101 revA, `512,00A010` on a revB. `000000` = the chip gives no Device ID, size `0` = no answer |
| `:GX9V#` | `n.n#` | supply voltage |
| `:GX9F#` | `n#` | temperature of the controller chip |
| `:GX9H#` `:GX9J#` | `0` or `1`, `#` | home switch of axis 1 / 2 is on |

## WiFi and Ethernet

A name or password may be sent in base64, for characters a command can't carry (`#`, `:`, spaces).
The settings commands answer `1#` when done and `0` when the value is wrong.

| Command | Reply | What |
|---|---|---|
| `:WSname#` | `1#` / 0 | network to join |
| `:WPpassword#` | `1#` / 0 | its password, 8 or more characters, then it connects. `:WP#` = an open network |
| `:WL?#` | `C:n#`, `N#`, `F#`, `L#`, `D#` or `U#` | connected with `n`% signal, network not found, failed, lost, disconnected, unknown |
| `:WLI#` | `name,signal,3,address#` | the network it is on; `0#` when none |
| `:WLS#` | `name,signal,security:...#` | networks in range; `0#` while still searching, ask again |
| `:WLE#` | the same | and joins the strongest SmartEye network |
| `:WLD#` | `0#` | leave the network |
| `:WLC#` | `1#` | start WiFi again with the settings as they are |
| `:WLZ#` | `1#` | WiFi back to the settings of a new mount, and start it again |
| `:WLP#` | `n#` | transmitter power, 1 to 5 |
| `:WLPn#` | `1#` | set it |
| `:WAname#` | `1#` / 0 | name of the mount's own access point (after the model's prefix), 1 to 25 characters; used after `:WLC#` or a restart |
| `:WBpassword#` | `1#` / 0 | its password, 8 or more characters; `\|` stands for a space |
| `:WL>#` | `name:password#` | name and password of the access point |
| `:WHS?#` | `0` or `1`, `#` | the access point is on |
| `:WHS:E#` `:WHS:D#` | `1#` / 0 | access point on / off. Saved |
| `:WHB?#` | `0` or `1`, `#` | the commands over Bluetooth LE are on |
| `:WHB:E#` `:WHB:D#` | `1#` / 0 | Bluetooth on / off, at once. Saved. Off drops the program that is connected. On, it doesn't run when WiFi would be left with too little memory; `ble.state` in the dashboard's `/api/status` says so. While it runs, WiFi uses modem sleep: answers over WiFi can take a little longer |
| `:WCH?#` | `n#` | channel of the access point |
| `:WCHn#` | `1#` / 0 | set it, 1 to 11 |
| `:GVE#` | `UP:speed:address:mask:gateway#` | Ethernet (NYX-101Pro, NYX-120); `DN` instead of `UP` without a cable |
| `:WED?#` | `0` or `1`, `#` | Ethernet gets its address by DHCP (NYX-101Pro, NYX-120) |
| `:WED:E#` `:WED:D#` | `1#` | DHCP on / off; off uses the static address below. Saved, and Ethernet starts again |
| `:WEI?#` | `address,mask,gateway#` | the static address of Ethernet, e.g. `172.16.10.111,255.255.255.0,172.16.10.1`; it is kept while DHCP is on |
| `:WEIaddress,mask,gateway#` | `1#` / 0 | set it and turn DHCP off. Saved, and Ethernet starts again. The gateway is also the DNS server. Address and mask must not be `0.0.0.0` |

## System

| Command | Reply | What |
|---|---|---|
| `:GVP#` | `NYX-88#` | product: `NYX-88`, `NYX-101`, `NYX-101Pro` or `NYX-120` |
| `:GVN#` | `2.1.1#` | firmware version. The last number is the board: on a NYX-101 1 = revA, 2 = revB |
| `:GVM#` | `NYX-88 2.1.1#` | both |
| `:GVD#` `:GVT#` | `Dec 16 2026#`, `12:07:35#` | date and time of the build |
| `:GVU#` | `PEG_NYX-88:d6a5d8#` | unit id |
| `:GVY#` | `n#` | seconds since switching on |
| `:GVC#` | text, `#` | about the controller chip |
| `:GVI#` | `USB#` | the interface this command came in on: `USB` serial port, `ETH` Ethernet, `WIFI` the network the mount joined, `AP` the mount's own access point, `BLE` Bluetooth LE, `HC` hand controller. `TCP` = over the network, but the address it came to is none of the mount's (yet) |
| `:GXEE#` | `1` | the coordinates are topocentric |
| `:SX97,n#` | 1 / 0 | beeper: 0 off, 1 on (saved); 2 beep, 3 alert, 4 click to try it |
| `:SBn#` | `1`, then the new rate | baud rate of this connection: 0 = 115200, 1 = 57600, 2 = 38400, 3 = 28800, 4 = 19200, 5 = 14400, 6 = 9600, 7 = 4800, 8 = 2400, 9 = 1200, `A` = 230400, `B` = 460800 |
| `:ECtext#` | none | writes the text into the debug log (debug builds) |
| `:ERESET#` | none | restart |
| `:EUPDATEn#` | one byte: 6 or 24 | NYX-101, USB serial port only: new firmware of n bytes follows, see below |
| `:ENVCLEAR#` | `1#` | all settings back to those of a new mount, at the next start |

### New firmware over the serial port

The NYX-101 has a USB serial chip, so no DFU like the other models; the firmware that runs takes the new one itself
(`src/comms/serial_update.cpp`). `tools/nyx_update.py` does all of this.

1. Optional, for speed: `:SBB#` (460800 baud). The restart brings the mount back to 115200.
2. `:EUPDATEn#`, n = the size of `firmware.bin` in bytes. The answer is one byte: 6 (ACK) = send block 0; 24 (CAN) =
   refused: the mount slews, another update runs, or n doesn't fit. When it says 6 it has stopped tracking and guiding,
   switched the motors off and locked the brake; they stay so until the transfer ends.
3. Block k, from 0: k in 2 bytes, bytes k\*1024 to k\*1024+1023 of the file (the last block has what is left), then
   CRC-32 (as zlib.crc32) of the number and the bytes, 4 bytes. Numbers low byte first. After each block wait for one
   answer byte:
   - 6 (ACK): written, send the next one. A block that comes again (its ACK got lost) is answered with 6, not written again
   - 21 (NAK): the checksum was wrong, or bytes went missing (500 ms without one in the middle of a block): send the same block again
   - 24 (CAN): given up, the mount keeps its firmware
   - 4 (EOT): after the last block: the image is good, the mount restarts with it
4. Nothing for 10 s: the mount gives up and keeps its firmware.

Other bytes that come meanwhile are debug lines; none of the four is in them. The mount uses the new firmware only if
it is for the same model and revision: the image must have the folder name of the model on the update server
(`NYX101_A`, `NYX101_B`) as a string of its own. Otherwise the answer to the last block is 24. Over TCP, Bluetooth
and on the S3 models `:EUPDATE#` is an unknown command (`0`); the S3 models take firmware over DFU (`tools/nyx_update.py`).

## Error numbers of :GE#

| `:GE#` | Means |
|---|---|
| 00 | none |
| 01 | refused (also used for "no" by `:GX89#` and `:GXA0#`) |
| 02 | unknown command |
| 03 | `:Te#` on an alt/az mount before the date and time are set |
| 04 | value out of range |
| 05 | value in the wrong format |
| 06 | the alignment failed: no model fits the stars |
| 07 | no alignment is running |
| 08 | an alignment is already running |
| 10 | parked |
| 11 | park failed |
| 12 | not parked |
| 13 | no park position |
| 16 | below the horizon |
| 17 | above the overhead limit |
| 18 | standby: motors off, or the date and time aren't set |
| 19 | parked (for a goto) |
| 20 | a goto is running |
| 21 | outside the limits |
| 22 | hardware fault |
| 23 | already moving |
| 24 | other |
