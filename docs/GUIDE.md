# Ambient+ guide

Installing and using Ambient+.

[Install](#install) · [First run](#first-run) · [The app](#the-app) · [Modes](#modes) · [Settings](#settings) ·
[Album art](#music-and-album-art) · [Removing it](#turning-it-off-and-removing-it) · [Problems](#problems) ·
[Reporting a problem](#reporting-a-problem)

## What you need

- A Kia or Hyundai with a **Gen5W navigation head unit**, and ambient lighting whose colour you can choose in the car's
  settings. The NEMESIS package is only for the Kia EV6 and Niro EV (2023), and Hyundai Ioniq 5 and
  Ioniq 6, from the US or Canada, and the Ioniq 6 from Singapore.
- **HMG-API** 1.0.0 or later (1.1.0 or later if you also have NEMESIS 1.17 or later), or **NEMESIS** 1.17.2 or later on its
  own. (NEMESIS 1.17.4 or later is better: it protects an update against a power cut and full storage.)
- A USB drive formatted FAT32.

## Install

Pick **one** route, HMG-API or NEMESIS, never both. Before you start, park in P with the car on, remove any other lighting
mod, and note your own ambient light **colour and brightness** (Settings > Vehicle > Lights > Ambient light), so you can
tell later that they came back.

### Through HMG-API, from USB

1. Unzip `ambient-plus-v0.1.2-hmgapi-usb.zip` onto the top level of the drive. Leave no other Ambient+ zip in its
   `HMGAPI/updates` folder.
2. Turn **ADB over USB off**: while it's on, the USB port can't read the drive.
3. Plug the drive in and install Ambient+ from HMG-API's updates page.
4. Check what HMG-API says the mod uses: the readings `speed`, `gear.park` and `pedal.accel`, and four points marked
   **observe** (read only), two in the CarPlay app and two in the Android Auto app. One more isn't listed, because HMG-API has no name for
   it: the Android Auto method that receives the song's cover.
5. Apply, and restart the head unit when asked.

### Through NEMESIS, from USB

1. Unzip `ambient-plus-v0.1.2-nemesis-usb.zip` onto the top level of the drive.
2. Plug the drive in and confirm the install. Leave the car on until NEMESIS Manager says it's done. No restart is needed.
3. Open **NEMESIS Manager > My Packages > Ambient+ > Launch**.

The package adds an app and a service, and changes nothing in the head unit's own system. If the head unit restarts three
times in a row within 90 seconds of Ambient+ starting, Ambient+ stops itself and says so in the app.

### If an earlier Ambient+ is installed

Install the new version over it, the same way. Your settings and presets stay. The first time you open the app, a message
may tell you once about [Fast light changes](#fast-light-changes) and whether they're on.

If it won't install as an update (when going back to an older release, for example), or you're changing between HMG-API and
NEMESIS, remove the old one first. Its settings and presets go with it, so take a photo of the pages you changed.

## First run

1. Open **Ambient+** from its tile on the home screen, or from My Packages on NEMESIS. It starts on **Music**, **Auto**.
2. While parked, run **Settings > Lamp check and report**. For about 15 seconds the light shows red, green and blue, then
   three brightness levels, and then **your own colour and brightness come back**. The app asks what you saw.
3. Play a song over CarPlay. The light follows within a few seconds. Pause it, and your own light comes back after about
   a minute (10 seconds with [Fast light changes](#fast-light-changes) on).

## The app

<img src="screenshots/music-auto.png" alt="Music, Auto, at night (Android emulator, sample cover)" width="100%">

- **The switch** (top left) turns Ambient+ on and off. Off, your own light comes back at once.
- **The rail** (left) holds Music, Driving, Hybrid, Effects and Settings. **In use** marks the one lighting the car.
- **The mode bar** (top) picks the mode. The light changes only when you pick one.
- **The Now panel** (bottom left) shows the light's colour and brightness (the car's own scale, 1 to 10), and what
  Ambient+ is doing.
- **A red message** (top) means something keeps Ambient+ off the light, such as another lighting mod. See
  [Problems](#problems).

**Presets.** A setting you change takes effect at once. **Save** and **Save as new** then appear beside the presets, and if
you leave without saving, the app asks. A built-in preset can always be put back as shipped. Presets hold only a mode's
lighting, never the switch or anything under Settings.

## Fast light changes

Your car may save every light change to memory that wears out over time. This isn't confirmed. If it's true,
the damage would be permanent. So Ambient+ starts calm, and lively lighting is your choice.

| | Off (as installed) | On |
|---|---|---|
| **Most changes** | 120 an hour | 2 a second |
| **Auto, Christmas** | A new colour with each song and its big moments; steady brightness | Pulses with the beat, new colours with the bars |
| **Speed, Night Drive** | Four colour steps; steady brightness | Every colour; in Night Drive the music moves the brightness |
| **Solid, Efficiency** | The same | The same |
| **Every other mode** | Can be set up, but your own light stays on | Runs |

To turn it on, press **Turn on** on a mode's page, or use the switch in **Settings**, while in Park. Ambient+ then shows you the
risks and asks you to confirm twice. You can turn it off at any time.

At the hourly limit the light keeps its colour, and the Now panel says when the next change can come. Turning Ambient+ off
always gives your own light back at once.

## Modes

Modes marked ⚡ need [Fast light changes](#fast-light-changes).

### Music modes

**Auto** is the default, and needs no adjusting. It takes its colours from the album art and changes them with the song.
Black-and-white covers light mostly white, with one or two colours that suit them. With no cover, it uses your own
ambient colour and colours that go with it. Podcasts and talk radio keep one steady colour.

| Auto's setting | What it does |
|---|---|
| **Brightness** | The brightest it goes, 1 to 10 |
| **Music response** ⚡ | **Subtle:** gentle pulses, a new colour every two bars or so. **Balanced:** pulses on the bar's strong beats, a new colour every bar. **Expressive:** a new colour every other beat or so, and strong pulses where there's room |
| **Brightness changes** ⚡ | How far it dims between beats: **Steady** (not at all), **Small**, **Medium** or **Large** |

**Frequencies** ⚡ gives bass, mids and highs a colour each, and the loudest lights the cabin. You choose the number of
bands, their colours and their ranges.

**Pulse** ⚡ brightens one colour on the beat. **Set as ambient light color** also makes it the car's own ambient colour.

**Color Steps** ⚡ moves around the colour wheel on the beat. **Color step** sets how far.

**Christmas** works like Auto, in red, green, gold and warm white. When nothing plays, its colours take turns instead of
your own light coming back. It's in the app from 1 December to 6 January. The rest of the year, tap the name **Ambient+** (top left) five
times to show it, and five more to hide it.

Frequencies, Pulse and Color Steps can use the **Album colors** too. Their presets are already tuned. If one doesn't suit
your music, **Fine-tuning > Show** opens the detailed controls: for example, raise **Band sensitivity** for a band that
never lights.

### Driving modes

**Speed**, **Power**, **Pedal** and **Efficiency** colour the light from the car, with no music needed. Power and Efficiency
are for electric cars. Power and Pedal need ⚡. **Pedal** changes as you press the accelerator, and fades back as you ease off. Set the **Colors** at
each end, the **Range** they cover, the **Brightness**, and **Dimmed in Dark** (dimmer when the headlights are on). The graph
shows the current drive in the light's colours.

In Speed and Night Drive, **Speed limit** stretches the colours to the limit your car shows on its cluster: the high colour comes
at the limit, or 5 or 10 mph (10 or 20 km/h) over it. While the car shows no limit, your own range counts. The car's sign can be
late or wrong, so drive by the signs on the road.

### Hybrid modes

- **Night Drive:** speed picks the colour (0 to 80 mph unless you change it) while music plays.
- **Drive Mode Pulse** ⚡: the car's drive-mode colour, brighter on the beat.

### Effects

Effects need neither music nor the car's data. Each has a Brightness setting.

| Effect | Settings |
|---|---|
| **Solid** | One colour |
| **Alternate** ⚡ | Two colours; each stays 1.2, 3 or 6 seconds |
| **Breathe** ⚡ | One or two colours; a breath every 2.5, 5 or 8 seconds; how far each one dims |
| **Rainbow** ⚡ | Through the colours in 20, 45 or 90 seconds |

## Settings

- **Fast light changes** (off by default): [see above](#fast-light-changes).
- **Light timing** ⚡ lines the light up with the sound, from 100 ms later to 200 ms earlier. Play a steady click track
  (search "metronome 120 BPM"), press **Start the test**, wait 15 seconds, and move the slider until flash and click land
  together: right if the flash comes late, left if it's early. To be precise, find where it looks wrong on each side, and
  set the slider halfway between.
- **Calmer while driving** ⚡ (on by default) softens Auto, Night Drive, Christmas, Pedal and the effects whenever the car
  isn't in Park.
- **Highlight color** is the app's own accent colour. **Match light** follows the light.
- **Lamp check and report** tests the light and [makes a report](#reporting-a-problem).
- **Album art from other players** (here on NEMESIS only, off by default): see below.

## Music and album art

Ambient+ is built to follow **CarPlay** (wired or wireless), Android Auto, USB, Bluetooth and apps on the head unit. AM/FM and SiriusXM aren't supported. During Siri and short calls the light keeps its
colour; after a minute your own light comes back. With Fast light changes on, it comes back at once (in Christmas, the
fairy lights).

Only the cover picture is used: no song titles, artists or phone names.

| Cover from | With HMG-API | With NEMESIS |
|---|---|---|
| **CarPlay** | On by default. For wireless, turn on **Song, artist and album art** in the wireless CarPlay mod | Built in. For wireless, you need the package `projection.carplay-aa` |
| **Android Auto** | On by default | Built in |
| **USB, Bluetooth, apps** | Off by default. Many players give no cover | Off by default. Turn it on in Ambient+'s own Settings |

With HMG-API, each of these has a switch on Ambient+'s page there: **Album art from CarPlay**, **Album art from Android
Auto** and **Album art from other players**.

## Turning it off and removing it

- **To turn it off,** use the switch at the top left of the app. Your own light comes back at once.
- **To remove it,** remove Ambient+ in HMG-API and apply, or uninstall it in NEMESIS Manager > My Packages. Everything it
  added goes, settings included. None of the car's own files were changed.

## Problems

| What you see | What to do |
|---|---|
| **The light stays the same** | It may be calm on purpose: see [Fast light changes](#fast-light-changes). On ⚡ modes your own light stays on until you turn it on |
| **The light doesn't follow the music** | Check that the switch is on, Music is marked **In use**, there's no red message, and the music plays over CarPlay |
| **No album colours** | On wireless CarPlay, check the setting or package [above](#music-and-album-art). If it's right, [report it](#reporting-a-problem) |
| **"Another lighting mod is installed"** | Remove the other mod. Ambient+ leaves the light alone until then |
| **"Ambient+ has paused"** (NEMESIS) | **After restarts:** if they go on while it's paused, the cause isn't Ambient+. Once that's solved, switch Ambient+ off and on. **Storage full:** free some up, and it starts again by itself |
| **Your own colour didn't come back** | Turn Ambient+ off. If that doesn't help, set the colour again in the car's settings, and report it |
| **CarPlay or Android Auto acts up** (HMG-API) | Turn off **Album art from CarPlay** or **Album art from Android Auto** in HMG-API. If it carries on, remove Ambient+ and apply, and report it |

## Reporting a problem

1. Park, plug in a USB drive, and leave the music playing if that's the problem.
2. Run **Settings > Lamp check and report** and say what you saw. The full report is saved on the drive, in
   `Ambient+ reports`. Without a drive, scan the QR code with your phone: it holds a summary.
3. Open an issue under **Issues** on GitHub with the report, your car's model, year and country, what was playing, and what
   the light did.

Please post one even if everything works.

**Issues are public.** The report holds the head unit's software version, your mods or packages and their versions, the
light test's results and your own light colour, the car's speed, speed limit, Park, pedal and motor readings, which sound outputs
were playing,
your Ambient+ settings, and recent log lines from Ambient+ and HMG-API, with the app's last crash if there was one.
