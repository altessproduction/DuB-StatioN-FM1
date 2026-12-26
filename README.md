# DuBStatioN — two decks, a computer's audio through the ISO filter, a dub siren, an echo, a reverb, on the M-VAVE FM-1

<p align="center"><img src="docs/logo.jpg" alt="DuBStatioN — the speaker wall, four coloured woofers" width="325"></p>

Firmware identity: **FM-1_23456** — fixed: the hub keeps one FM-1_ number per firmware, the same from release to release, so a player installs the new version under the same card.

An alternative firmware for the **M-VAVE FM-1**: two MP3 decks that crossfade into each other on their own,
locked to the tempo, an **ISO filter** (four bands with kill switches on the first four white keys, the same
formulas as our web project [DUBSTATION](https://github.com/altessproduction/DUBSTATION), its curve and the
spectrum drawn on screen) that also takes **the computer's own audio over USB — or a USB sound card's** (a
mixer, a microphone, a controller's interface, through the same powered hub the stick uses), two **send keys**
on the last white keys throwing whatever plays into the echo or the reverb while held, a sound-system
**dub siren** whose **tape echo** — DUB-BOX-FM1's — answers it every time, behind the FX button, a
**reverb** behind the ENV button, and the music read from a **USB stick** (MP3 and M3U playlists) or sent by
a computer on the unit's USB port — where the **HOME page's four knobs turn into that channel's**
(the volume, the LOW, the HIGH, the DJ filter) above a **VU meter** and the knobs' own bars. Every working
key has its **LED**: lit for good so the hand finds it in the dark, blinking while it works. Built on
[fm1-base](https://github.com/charlesvestal/fm1-base) (and felucca-bsp), licensed **MPL-2.0**.

> The firmware is named `DuBStatioN` (`fm1.toml`, `app.h`); its build files are lower-case
> (`dubstation.fwsc`, `dubstation_host`). The full, honest state of the release is in
> [docs/NOTICE.md](docs/NOTICE.md) — read it before installing.

![The boot screen](docs/screenshots/00-boot-splash.png)

---

## About this guide

This is the unit's manual: every page of the screen, every control the firmware uses, what lights and when.
Names below are the **panel's names**. The FM-1 has six encoders (`MASTER`, `SELECT`, `ALGORITHM`,
`PRESETS`, `KNOB 1`–`KNOB 4`), fourteen buttons (`FX`, `SEL`, `ENV`, `LFO`, `EDIT`, `GLO`, `HOME`, `SAVE`,
`ARP`, `SEQ`, `PLAY`, `REC`, `OCT-`, `OCT+`), eleven black keys (`Op1`–`Op6`, `Pit`, `Glo`, `Mono`, `Poly`,
`Shift`) and sixteen white keys. DuBStatioN uses most of them; the ones it leaves alone are marked spare.

**Shift** is the rightmost black key. It layers a second duty onto the knobs and some buttons; decks A and B
share the four knobs through it. Where a control differs per page, the page's section says so.

## The unit at a glance

![DuBStatioN control map](docs/panel.png)

A photo of the real panel, annotated: **orange** numbers mark what DuBStatioN uses, grey ones are spare
(the pad rows were removed with the sampler voice); the legend under the photo gives each control's duty
in the firmware.

### The LEDs — what lights, what blinks

Every key below is **lit for good** — its LED stays on so the hand finds it in a dark room — and **blinks
while it works** (128 ms lit, 128 ms unlit, all of them together):

| Key | Lit for good | Blinks while |
|---|---|---|
| `Op1` / `Op6` | always | its deck plays |
| `Op2` / `Op7` | always | a cue point is memorised on its deck |
| `Op3` / `Op8` | always | its deck's pull-up runs |
| White keys 1–4 | their band passes | their band is cut |
| White key 15 (reverb send) | always | its send is held |
| White key 16 (echo send) | always | its send is held |
| `Poly` (the siren's fire) | always | the siren sounds |

The buttons light while pressed, `PLAY` keeps its green/red, and the unlit ones glow faintly so the panel
stays readable in the dark.

## Install

* From a firmware hub (fmhub): the release ships as `firmware/dubstation.fwsc` with `firmware.json` — the hub
  downloads and flashes it; the firmware answers FM-1_23456, the same number at every release.
* By hand: copy `dubstation.fwsc` to a stick, or use `fm1_install.py` / the companion tool from
  [fm1-base](https://github.com/charlesvestal/fm1-base). The loader is included: it installs over another
  firmware and uninstalls back.
* First boot: plug a FAT32 stick with MP3s (and optionally `.m3u` playlists). The screen lists it and the
  automix takes over.

## Two-deck workflow in 7 steps

1. **Plug the stick.** The screen lists folders and playlists; the cursor walks with `SELECT`.
2. **Load deck A.** On a playlist or folder line, `SEL` plays from there; deck A takes the first track.
3. **Load deck B.** The automix arms the other deck for the next track of the playlist — or impose one:
   `SAVE` on a line queues it as deck A's successor, `Shift + SAVE` for deck B (a busy deck refuses, the
   screen says `BUSY`).
4. **Let it mix.** With `AUTOMIX` set to `YES` (the `HOME` page) the transition starts on the beat, locked
   to the tempo (capped by `TEMPO CAP`); `ARP` starts a mix right now.
5. **Or drive the decks yourself.** With `AUTOMIX` on `NO` the two decks are yours: `SAVE` on an MP3
   line loads it on deck A, `Shift + SAVE` on deck B — each deck stops what it did and waits at its top, the
   transport keys (`Op1`/`Op6` play and hold, `Op2`/`Op7` the cue, `Op3`/`Op8` the pull-up) drive each one,
   nothing starts by itself, and the two may play together, each at its own fader.
6. **Cue and shape.** `OCT-`/`OCT+` send deck A/B to the headphones; each deck has its `FADER`, `LOW`,
   `HIGH` and `FILTER` on the four knobs (`Shift` reaches deck B's under deck A's).
7. **Play the room.** The four first white keys cut the bands; the last two send whatever plays into the
   echo and the reverb while held; `FX` opens the echo behind the siren; `ENV` opens the reverb; hold `Poly`
   (the second-to-last black key) and the dub siren sounds.

## The screen, page by page

### The stick list — what boots first

![The stick list](docs/screenshots/01-stick-list.png)

Folders (`MUSIQUE`, `SAMPLES`), playlists (`PLAYLIST.M3U`) and MP3s, one line each; `SELECT` walks, `SEL`
opens a folder or plays from a playlist/MP3 line, `SAVE` queues the line as the next track (`Shift + SAVE`
for deck B) — and with the automix off, `SAVE` **loads** the highlighted MP3 on deck A, `Shift + SAVE` on
deck B, the deck waiting at its top (the hint line says `SEL OPENS, SAVE LOADS A/B` then). The header names
the stick; the hint line at the bottom always says what the page's controls do right now.

### The decks — the home page

![The decks page](docs/screenshots/02-decks.png)

Deck A and deck B, the DJ-module look (new in 1.8.0): each deck its row — the letter, its track's title, the
track as a bar with the played part along its bottom and the **time that is left** inside it (`-1:59`) — and
under deck A the tempo the room hears (the deck that leads, its own beats at the rate it plays them, the
automix's re-timing included) with how far that deck is re-timed; deck B's own tempo and pitch under its row.
The mix word (`MIX` while the automix drives, `PAUSE`, `END`, `MANUAL` with the automix off and a deck loaded,
`NO PLAYLIST`) at the line's right, the stick's status when it is not well. The header carries the
**MASTER pot's** reading (`M:100%`). The bottom band is the players' console: each deck's four duties as
gauges (`G` the fader, `L` the low, `H` the high, `F` the filter — the duties `KNOB 1`–`KNOB 4` carry on this
page), the `SYNC` and `CUE` marks by them (lit when the deck is on the master's grid, or has a cue point
memorised), the **master's level** as two segmented bars in the middle, each player's run mark at its end
(a triangle while it plays, a square while it holds) and the sends' words (`ECH | REV`, lit while their key
is held).

![The decks page, a cue point memorised on deck A](docs/screenshots/02b-decks-cue.png)

The same page a moment after the cue key's first press: the word said at the top of the screen —
`CUE SET` and the point's time — and deck A's `CUE` mark lit at the left of the bottom band, while the track
plays on.

| Control | Action on this page |
|---|---|
| `PLAY` | pause / resume of the whole unit (the automix's clock stops with the sound) |
| `Op1` / `Op6` (black keys) | deck A / deck B: play and hold — the sound and its place stop together |
| `Op2` / `Op7` (black keys) | deck A / deck B: the cue — the first press memorises the point where the track is (playing or held: the play goes on), the presses after it bring the track back to the point and hold it there until the play key lets it go, `Shift` with the key erases the point |
| `Op3` / `Op8` (black keys) | deck A / deck B: the pull-up — the sound sweeps backwards, faster to the end, through the echo, and the deck is back at its top after four seconds |
| `OCT-` / `OCT+` | deck A / deck B in and out of the headphones (cue) |
| `PRESETS` (P) | nudge deck A on the beat grid |
| `ALGORITHM` (A) | nudge deck B on the beat grid |
| `KNOB 1` / `Shift + KNOB 1` | deck A fader / deck A high shelf |
| `KNOB 2` / `Shift + KNOB 2` | deck A low shelf / deck A DJ filter |
| `KNOB 3` / `Shift + KNOB 3` | deck B fader / deck B high shelf |
| `KNOB 4` / `Shift + KNOB 4` | deck B low shelf / deck B DJ filter |
| White keys 1–4 | cut / pass SUB, BASS, MID, TOP (lit = passes, blinking = cut) |
| White keys 15–16 | the momentary sends: the 16th throws whatever plays into the echo, the 15th into the reverb |
| `FX` / `ENV` / `LFO` / `GLO` / `HOME` / `SEL` | open the echo / the reverb / the siren / the ISO / the settings / the list |

In `COMPUTER` mode the port is the computer's and the decks are silent: the same four knobs become the computer
channel's — the volume, the LOW, the HIGH and the DJ filter — with the LEVEL strip's VU bars and the knobs' own
bars on the page (see [The computer's audio](#the-computers-audio--usb-on-computer)).

### Settings — `HOME`

![The settings page](docs/screenshots/03-settings.png)

`SELECT` walks the rows, `ALGORITHM` and `PRESETS` change the row's value, `SAVE` keeps the settings (they
survive reboots), `HOME` leaves.

| Setting | Choices | Role |
|---|---|---|
| AUTOMIX | YES / NO | Tempo-locked mixing; `NO` leaves the two decks to the user: `SAVE` loads deck A, `Shift + SAVE` deck B, the transport keys drive them, nothing starts by itself |
| LENGTH | 4, 8, 16, 32, 64 beats | Length of the mix between two tracks |
| KEY | LOCKED / VINYL | Speed changes without changing the sound's pitch, or like a record |
| TEMPO CAP | 4, 8, 16, 25 % | Maximum speed difference for locking two tracks |
| FADE | EQUAL PWR / LINEAR | Volume law during the mix |
| BASS | SWAPPED / NORMAL | The bass moves from one track to the other mid-mix, or runs continuously |
| OUTPUT | PHONES RIGHT / STEREO | Split: the left output is the master, the right one the headphones |
| AUTO TEMPO | YES / NO | The master tempo follows the first track, or is set by hand |
| TEMPO | 30.0 to 300.0 BPM | Master tempo when AUTO TEMPO is NO |
| REPEAT | YES / NO | Play the playlist again at the end |
| USB | USB CARD / COMPUTER / USB STICK | The port's role: a UAC1 sound card's audio in, the computer's USB sound card, or the stick's reader — the three choices turn with `ALGORITHM`, one a detent |
| COMPUTER | 0 dB … −24 dB, MUTED | The level of the computer's — or the card's — audio: 0 dB as sent, −3 dB a step |

### The computer's audio — `USB` on `COMPUTER`

![The settings page, its lower rows](docs/screenshots/12-settings-usb.png)

The unit's USB port serves the stick, the computer or a sound card, never two at once; the `USB` row chooses.
On `COMPUTER`, the unit is the computer's USB sound card (`DuBStatioN FM-1`, stereo 44.1 kHz): connect it to
the computer, pick it as the output device, and whatever the computer plays enters the unit **on the decks'
bus, before the ISO filter**. The four first white keys cut its bands, the four `GLO` pages shape it, the
spectrum on the ISO pages shows it, and the dub siren (with its echo and the reverb) joins after the filter,
as with the decks. The `COMPUTER` row is that input's level: `ALGORITHM` turns it up, `PRESETS` down, one
step of 3 dB a detent.

The computer's audio is an input of its own — the decks' faders and the automix leave it alone — and when a
playlist is loaded, `PLAY` pauses the unit as always: a paused unit is silent, the computer's audio included.
The last two white keys act on it like on the decks: hold the last one and the computer's sound goes into the
echo, hold the one before it and it goes into the reverb.

### The sound card's audio — `USB` on `USB CARD`

![The settings page in CARD mode](docs/screenshots/card-settings.png)

The third choice makes the port a **host that takes a UAC1 sound card's audio** instead of the stick's files:
a mixer's line out, a USB microphone, a controller's audio interface — anything that shows up as a plain
microphone on a computer — plugged into the same **powered** USB hub (the FM-1 gives the port no power, as
with the stick). The card's signal enters **exactly like the computer's audio does**: before the ISO filter,
through the `COMPUTER` row's level and the HOME page's channel, under the kills and the `GLO` pages, with the
siren, the echo, the reverb and the send keys behind. The card must offer **16-bit PCM at 44.1 kHz, mono or
stereo, packets of at most 255 bytes** (44.1 stereo is 176–180) — a card that only does 48 kHz or 24-bit is
not usable (the two rates differ by 9 %, too much to follow). The choice stays exclusive: in `USB CARD` mode
a stick or a controller on the hub waits for its own mode, and mounts again the moment the row is back. The
row walks `USB STICK → COMPUTER → USB CARD` with `ALGORITHM` and wraps. The descriptor walk follows SUM-1's
(MPL-2.0), whose author runs cards on real FM-1s through hubs. **Validated on a real FM-1** (1.1.0: a
powered hub and a UAC1 sound card, the signal through the filter and back out).

![The computer's channel on HOME](docs/screenshots/13-pc-home.png)

In `COMPUTER` mode the home page is the computer channel's, and the four knobs stop being the decks' (the decks
are silent): `KNOB 1` the volume (the decks' audio taper, 0–100), `KNOB 2` the LOW shelf (250 Hz, ±12 dB),
`KNOB 3` the HIGH shelf (4 kHz, ±12 dB), `KNOB 4` the DJ filter (−16–16: the low pass sweeps 200 Hz–16 kHz, the
middle is bypass, the high pass 20 Hz–8 kHz — the decks' own filter). The page shows the channel: the `LEVEL`
strip's two VU bars — under the LEVEL header and its `COMPUTER` row's value, each bar log-scaled −48–0 dB
with the peak held as a tick — and the four knobs' bars with their values (`VOL 80`, `3 DB`, `5 HIGH`). The
channel sits before the ISO — the kills and the `GLO` pages still act on it — and its shelves and filter are
the decks' own math, so the computer channel sounds like a deck. The knob values are live, as the decks' are:
at boot the volume is full, the shelves flat, the filter off; the `COMPUTER` row stays the fixed trim behind
the knob. Measured on the simulator (`tests/pcfx.txt`, then `tests/pcfxcheck.py`): the fader at 50 is −12 dB
on both tones (the taper's square), the LOW −12 takes the 60 Hz down 11.9 dB and leaves the 3 kHz, the
HIGH +12 lifts the 3 kHz by 3.2 dB at the shelf's knee and leaves the 60 Hz, the filter full low takes the
3 kHz down 47 dB and leaves the 60 Hz, full high takes the 60 Hz down 87 dB and leaves the 3 kHz at the high
pass's knee, and off puts both back.

### The ISO filter — `GLO`

![ISO volume page](docs/screenshots/04-iso-volume.png)
![ISO cutoff page](docs/screenshots/05-iso-cutoff.png)
![ISO reso page](docs/screenshots/06-iso-reso.png)
![ISO eq page](docs/screenshots/07-iso-eq.png)

Four real bands (SUB, BASS, MID, TOP) in Linkwitz-Riley cascades, the bords at the geometric midpoints, the
allpass compensation that keeps the sum flat, the edge stiffening to 48 dB/oct facing a cut band. `GLO`
opens the pages and walks them (`Shift + GLO` leaves); each page gives `KNOB 1`–`KNOB 4` to SUB, BASS, MID,
TOP in that order:

| Page (GLO) | KNOB 1–4 | Range |
|---|---|---|
| **VOLUME** | each band's gain | ±12 dB, 1 dB a step |
| **CUTOFF** | each band's split point | a quarter octave a step |
| **RESO** | each band's edge Q | 0.5 to 8 |
| **EQ** | each band's parametric bell | on/off, gain, frequency |

The screen's lower half draws the four bands' curves, their sum (flat at neutral settings, hollowed by a
kill) and the spectrum of the sound passing through. The four first white keys cut or pass their band —
with the ~8 ms ramp at the cut and ~20 ms at the return, no click.

### The echo — `FX`

![The echo page](docs/screenshots/08-echo.png)

The dub siren's echo, a **tape echo** taken from DUB-BOX-FM1 (our dub box, where it answered the siren every
single time): the time glides to its target like a tape sagging, the read head wanders (a wow and a flutter),
and the repeats pass the tone's damping and a soft clip, warming pass by pass. The echo's input is the siren's
send (`ECHO` on the siren's page 1) plus the **echo send key** (the last white key, 1.5.0) — **no fire gate,
no queue: while the siren sings, the echo answers, every time**; when it stops, the repeats ring themselves
out, and a new fire adds to what still rings, the way a tape loop keeps turning. Past the 90th share of the
feedback the loop sits a hair past unity and holds whatever it holds (the sound-system's endless tape), and
past the hold the larsen builds, its gain a slow random walk, a hiss seeding it out of silence. The memory is
one fixed ring of 743 ms — a hand on TIME never tears what still rings. The tape can also run on the playing
track's beat: `A` (the ALGORITHM encoder, free on this page) cycles the sync — **FREE, 1/16, 1/8, 1/4, 1/2,
1 BEAT** — and while it holds, the TIME row shows the division and the ms it makes of the tempo the room
hears, a hand on TIME walks the divisions, and the tempo changing (a mix, a re-time) glides the tape to its
new beat, the sag carrying it.

Two engines share the band, two engines rather than modes of one: **TAPE**, the one head above, both speakers the same, and **PING PONG** (`Shift + K4` swaps): a second
head two times further down the same ring — the input's echo lands left at T, the second head hands it right
at 2T, and its return feeds the loop, so the repeats walk T, 2T, 3T across the speakers. No second memory:
the FM-1's pool holds one tape, so the doubled read caps the doubled time — T stops at half the ring (~370 ms;
a synced time past it clamps there).

| Row | Knob | Range — default |
|---|---|---|
| FEEDBACK | `KNOB 1` | 0–127 % — **70 %**; past 90 % the loop holds, past the hold the larsen |
| TIME | `KNOB 2` | 50–300 ms — **300 ms** (synced: the division walks, the ms follow the beat) |
| TONE | `KNOB 3` | the repeats' damping, a semitone a step; **OPEN** = undamped |
| DRIVE | `KNOB 4` | 1.0–6.0 — **2.0** |
| WOW | `Shift + KNOB 2` | 0–100 % wow and flutter — **35 %** |
| MODE | `Shift + KNOB 4` | **TAPE** or **PING PONG** — the second head crossed L/R |
| SYNC | `ALGORITHM` (A) | FREE, 1/16, 1/8, 1/4, 1/2, 1 BEAT — the playing track's tempo; **FREE** at boot |
| TAIL | — | **RINGS OUT** — or **ENDLESS** past the hold |

### The reverb — `ENV`

![The reverb page](docs/screenshots/09-reverb.png)

A momentary send, the reverb answering like the echo: the players' path itself never passes through — the decks
and the computer's audio stay clean until the second-to-last white key is held, and whatever plays feeds the bank
while it is, ringing out ROOM past the release. The siren's own send (`REVERB` on the siren's page 1) sings
regardless of the key. The bank is DUBSTATION's: damped combs and allpasses per channel (detuned for width), the
return through a resonant low pass, straight to the master and outside the kill switches.
`DW` is the return's level — **0.8 at boot**; 0 is off. The return is staged **loud enough to hear**
(1.3.0: the staging was raised about 5 dB — on sustained bass it lands near four and a half times the send,
a hit's first ring at about a half, under the return's low pass — the user's unit had barely heard it
before) and carries its own soft knee: the ring lasts ROOM whatever the knob, and a hot ROOM never rails
the mix. Idle, the bank rests like the echo's tape: past a room's ring the work stops, the next send wakes it.

Two kinds share the banks, two engines of their own: **ROOM**, the
Schroeder room above, and **SPRING** (`Shift + K1` swaps): the same combs whose loop loses its floor (a
one-pole takes the lows out — they do not recirculate, the twang keeps the middle) and whose return passes
two short allpasses more, the wire's dispersion, the chirp a spring answer carries. The spring's states
start from zero on the swap — no old ring carried into the new wire.

| Row | Knob | Range — default |
|---|---|---|
| ROOM | `KNOB 1` | 0.3–8 s (the ring's RT60) — **2.2 s** |
| DAMPING | `KNOB 2` | 200–16000 Hz — **8000 Hz** |
| CUTOFF | `KNOB 3` | 200–16000 Hz — **2230 Hz** |
| RESO | `KNOB 4` | Q 0.5–8 — **2.0** |
| DW | `Shift + KNOB 2` | 0–150 %, 5 % a step — **80 %** |
| TYPE | `Shift + KNOB 1` | **ROOM** or **SPRING** — the same banks, the spring's loop and chirp |

If the room feels too dry: turn `DW` up (`Shift + K2`), hold the send key longer, and remember the return's
`CUTOFF` at 2230 Hz keeps it dark — a higher `CUTOFF` brightens it.

### The dub siren — `LFO`

![The siren's presets page](docs/screenshots/10-siren-presets.png)
![The siren's modulation page](docs/screenshots/11-siren-modulation.png)

A sound-system siren, NJD style — DUB-BOX-FM1's voice: one oscillator swept by an LFO across five curves
(WAIL the slow up and down, HILO the two tone, RAMP the yelp's charge and snap, SWEEP the fall, SPACE the
sample and hold), straight into the mix and the headphones, leaving only by two sends — `ECHO` (the FX
button's module) and `REVERB` (the ENV button's module). The `LFO` button opens the module and walks its two
pages; the third press leaves it (`Shift` has no part in the walk). The fire key (the second-to-last black
key, `Poly` on the panel) sounds the siren **while held** — its LED is lit for good and blinks while the
siren sounds (1.2.0) — and its gate is the key's level, read in the audio path: however busy the decks'
analysis is, a tap held past any scan sounds, and the echo answers.

**The keyboard is a pad grid** while the module's page is open — one 27-byte keymap (ligne<<4|colonne)
projecting the FM-1's keyboard in zigzag on five rows, each case a pitch of its own: a
free key held sounds the voice at its case's note, the lowest held key wins, and the pads' bus is the scan
itself (a pad held past any stall sounds, exactly like the fire key). The keys with other duties keep them —
the ISO's kills, the decks' transports, the two sends, `Shift` — and the fire key keeps the module's own
pitch. Off the module the keys are nobody's. **GLIDE** (`Shift + KNOB 3`, page 2, OFF–10) is the slide: the base pitch walks to its target, a one-pole whose time constant is 400/gld ms (40 ms at
10, 400 ms at 1) — pad to pad, pad to fire key, the siren bends instead of jumping; a fresh note snaps, it
never glides from silence.

| Page 1 — PRESETS | | Page 2 — MODULATION | |
|---|---|---|---|
| `KNOB 1` | the preset, 1 of 12 | `KNOB 1` | the sweep's depth, 0–24 semitones |
| `KNOB 2` | the wave: SINE, TRIANGLE, SAW, SQUARE, PULSE | `KNOB 2` | the LFO's rate, 0.1–25 Hz |
| `KNOB 3` | the base pitch, 0–36 semitones | `KNOB 3` | the LFO's curve: WAIL, HILO, RAMP, SWEEP, SPACE |
| `KNOB 4` | the ECHO send, 0–100 % | `KNOB 4` | the sync: FREE, 1/4 BEAT, 1/2 BEAT, 1 BEAT |
| `Shift + KNOB 4` | the REVERB send, 0–100 % — **45 %** at boot | `Shift + KNOB 3` | the glide, OFF–10 — **OFF** at boot |
| | | `Shift + KNOB 4` | the siren's level, −24…+6 dB |

On both pages `PRESETS` (P) loads the next/previous preset and `ALGORITHM` (A) moves the LFO's rate; a hand
on the rate takes the sync off. The twelve presets are DUBSTATION's and shape the **voice only** — the sends,
the level, the glide and the echo's knobs are not their business: **WAIL, CHOP, SOFT, YELP, MOAN, STEP,
ALARM, DEEP, CRUSH, TONE, RING, FAT**. Each preset is a compact shape of its own — one byte a parameter,
the rate in tenths of a hertz — and every row's bounds and default live in one descriptor table the boot
seeds from and the knobs clamp by. When the sync is not FREE the LFO locks to the master tempo (the screen
shows the BPM).

## Complete control table

| Control | Mode | Action |
|---|---|---|
| `MASTER` | always | the output volume |
| `SELECT` | always | the list's rows, the settings' rows |
| `ALGORITHM` (A) | decks page | nudge deck B on the beat grid |
| `ALGORITHM` (A) | settings page | change the row's value |
| `ALGORITHM` (A) | siren pages | the LFO's rate |
| `ALGORITHM` (A) | echo page | the echo's sync: FREE, 1/16, 1/8, 1/4, 1/2, 1 BEAT on the playing track's tempo |
| `PRESETS` (P) | decks page | nudge deck A on the beat grid |
| `PRESETS` (P) | settings page | change the row's value |
| `PRESETS` (P) | siren pages | load the next / previous preset |
| `KNOB 1–4` | decks page | deck A: fader, low, high (Shift), filter (Shift) — deck B on KNOB 3–4 |
| `KNOB 1–4` | decks page, COMPUTER mode | the computer channel: volume, LOW, HIGH, DJ filter |
| `KNOB 1–4` | ISO pages | SUB, BASS, MID, TOP: the page's duty |
| `KNOB 1–4` | echo page | FEEDBACK, TIME (WOW on Shift+2), TONE, DRIVE (MODE on Shift+4) |
| `KNOB 1–4` | reverb page | ROOM (TYPE on Shift+1), DAMPING (DW on Shift+2), CUTOFF, RESO |
| `KNOB 1–4` | siren pages | see the siren's two tables above |
| `Shift + KNOB 3` | siren page 2 | the glide, OFF–10: the slide's time constant, 400/gld ms |
| White keys 5–14, black keys without a duty | siren page | a pad: the siren sounds while held at the keymap case's pitch — the lowest held key wins, the echo and the reverb answer it |
| `FX` | always | open the echo's page; `Shift + FX` leaves it |
| `ENV` | always | open the reverb's page; `Shift + ENV` leaves it |
| `LFO` | always | open the siren, walk its two pages, the third press leaves |
| `GLO` | always | open the ISO's four pages and walk them; `Shift + GLO` leaves |
| `HOME` | always | the settings page, in and out |
| `SEL` | decks page | open the stick's list |
| `SEL` | list page | open a folder, play from a playlist / MP3 line |
| `SAVE` | list page | queue the line as the next track on deck A; with the automix off: load the line's MP3 on deck A |
| `Shift + SAVE` | list page | queue the line as the next track on deck B; with the automix off: load it on deck B |
| `SAVE` | settings page | keep the settings (they survive reboots) |
| `ARP` | decks page | start the mix right now (nothing playing: the screen says so; the automix off: `AUTOMIX OFF`) |
| `PLAY` | always | pause / resume — the automix's clock stops with the sound; with the automix off it is always that, it never starts a playlist |
| `OCT-` / `OCT+` | decks page | deck A / deck B in and out of the headphones |
| White keys 1–4 | always | cut / pass the SUB, BASS, MID, TOP bands (lit = passes, blinking = cut) |
| White key 16 (echo send) | held | whatever plays goes into the tape echo; released, the repeats ring out on their own; the LED is lit for good and blinks while held |
| White key 15 (reverb send) | held | whatever plays goes into the reverb; released, the ring lasts ROOM; the LED is lit for good and blinks while held |
| `Op1` / `Op6` (black keys) | always | deck A / deck B: play and hold — the sound and its place stop together; the key's LED is lit for good and blinks while the deck plays |
| `Op2` / `Op7` (black keys) | always | deck A / deck B: the cue — the first press memorises the point where the track is, the presses after it return the track to it and hold, `Shift` with the key erases; the LED is lit for good and blinks while a point is memorised (Op7 is the key printed Pit) |
| `Op3` / `Op8` (black keys) | always | deck A / deck B: the pull-up — the sound sweeps backwards, faster to the end, the echo's send takes the spinback, and after four seconds the deck is back at its top and plays; the LED is lit for good and blinks while it runs (Op8 is the key printed Glo) |
| `Poly` (the second-to-last black key) | held | the dub siren's fire key: the voice sounds while held, the echo and the reverb ring out on release; the LED is lit for good and blinks while the siren sounds |
| `Shift` (the last black key) | held | the knobs' and some buttons' second duty |

## Building and testing

The same `app.c` builds for the unit and for a **desktop simulator** (a fake stick, the screen to PNGs, the
audio to WAV): `python3 ref/fm1-base/tools/build.py fm1-automix --host`, then a scenario walks the app —
`tests/` holds one per feature, each with its `expect` checks
(`build/host/dubstation_host tests/<name>.txt build/test`; 22 of them, ~300 checks: boot, echo, siren,
filter, playlist, queue, pace, ISO, reverb, the tails at release, the ROOM staging, the two send keys, the
echo's answers, the computer's audio, the computer channel's tone, the decks' transport, the manual mode, the
sound card, the sends' and the fire key's LEDs — plus the siren's pads and glide, the echo's ping-pong and
the reverb's spring), and the recordings get their verifiers (`isocheck.py`,
`filtcheck.py`, `wavcheck.py`, `tailcheck.py`, `roomcheck.py`, `sendscheck.py`, `computercheck.py`,
`answercheck.py`, `pcfxcheck.py`, `playercheck.py`, `manualcheck.py`):
`tests/answer.txt` (`answercheck.py`: the echo answers every fire), `tests/sync.txt` (the echo on the beat),
`tests/pcfx.txt` (`pcfxcheck.py`: the computer channel's four controls, measured), `tests/player.txt`
(`playercheck.py`: the black keys' transport and the cue — the return to the point is heard in the recording,
which matches the passage that followed the point, sample for sample), `tests/manual.txt` (`manualcheck.py`:
the manual mode, 18 stages — the loads start nothing, the two decks play together, the cue returns deck B to
its point, the pull-up lands deck A at its top, and after the automix is switched off mid-track the playing
track ends unheard after itself, the loaded one waiting until Op6 starts it), `tests/card.txt`
(`computercheck.py`: the sound card's audio through the ISO, the row's three choices), `tests/leds.txt`
(the sends' and the fire key's LEDs at rest and blinking, 13 checks) and `tests/computer.txt`
(`computercheck.py`: the computer's audio through the ISO). The
screenshots in this guide are the simulator's own `shot`
command walking every page (`tests/shots.txt`).

## Credits and license

* Built on [fm1-base](https://github.com/charlesvestal/fm1-base) by Charles Vestal and felucca-bsp — the
  FM-1's hardware, USB host, codec and toolchain live there.
* The ISO filter's formulas, the reverb's knobs and ranges, the echo's character and the siren's presets
  follow our web project [DUBSTATION](https://github.com/altessproduction/DUBSTATION).
* The sound card's descriptor walk follows SUM-1's (`src/usb/uac_host_desc.h`, grownseed, MPL-2.0) —
  its author streams cards on real FM-1s through hubs.
* MP3 decoding: [minimp3](https://github.com/lieff/minimp3) (public domain).
* DuBStatioN by [altessproduction](https://github.com/altessproduction) — licensed **MPL-2.0**, see
  [LICENSE](LICENSE).
