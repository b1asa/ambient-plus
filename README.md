<img src="docs/icon.png" alt="Ambient+ icon" width="96" align="right">

# Ambient+

**Ambient lighting that follows your music and your drive, for Kia and Hyundai Gen5W head units.**

![version](https://img.shields.io/badge/version-0.1.1-blue)
![runs on](https://img.shields.io/badge/runs%20on-HMG--API%20or%20NEMESIS-teal)
![license](https://img.shields.io/badge/license-GPL--3.0--or--later-lightgrey)

Play a song, and the cabin takes on the colours of its album art. Or let the light follow your speed or your efficiency.
With [Fast light changes](#fast-light-changes) on, it also pulses with the beat, and follows the motor and the accelerator.

<img src="docs/screenshots/music-auto.png" alt="Ambient+ on Music, Auto: the album cover, its colours and the light as it is now" width="100%">

<sub>Screenshots are from the Android emulator at the head unit's size, with sample music and a sample drive.</sub>

**[Download](../../releases)** · [Modes](#modes) · [Cars](#cars) · [Install](#install) ·
[Get help](#get-help) · [Full guide](docs/GUIDE.md)

## Highlights

- **Ready as installed.** Auto finds the colours and the song's big moments by itself.
- **Calm as it comes.** The light changes at most 120 times an hour, until you turn on Fast light changes.
- **Your own light comes back** when you pause the music, take a call or switch Ambient+ off.
- **Easy to undo.** It changes none of the car's own files, and removing it removes everything it added.

## Modes

| | Mode | What the light does |
|---|---|---|
| Music | **Auto** | Album-art colours that change with the song. The default |
| Music | **Frequencies** ⚡ | A colour each for bass, mids and highs; the loudest wins |
| Music | **Pulse** ⚡ | One colour, brighter on the beat |
| Music | **Color Steps** ⚡ | A new colour on the beat |
| Music | **Christmas** | Red, green, gold and snow white, with or without music. 1 December to 6 January |
| Driving | **Speed** | Changes colour with your speed, and can follow the speed limit your car shows |
| Driving | **Power** ⚡ | Shows how hard the motor pulls or regenerates |
| Driving | **Pedal** ⚡ | Follows the accelerator as you press it |
| Driving | **Efficiency** | Shows how efficiently you drive |
| Hybrid | **Night Drive** | Speed picks the colour while music plays |
| Hybrid | **Drive Mode Pulse** ⚡ | Your drive mode's colour, on the beat |
| Effects | **Solid** | One steady colour |
| Effects | **Alternate** ⚡ | Two colours taking turns |
| Effects | **Breathe** ⚡ | Slowly brightens and dims |
| Effects | **Rainbow** ⚡ | Travels through all the colours |

⚡ needs **Fast light changes**. Every mode has presets, and you can save your own.

### Fast light changes

Your car may save every light change to memory that wears out over time. This isn't confirmed, and it's being tested. If it's
true, the damage would be permanent. So Ambient+ changes the light at most 120 times an hour, and lively lighting is your
choice: **Settings > Fast light changes**, while parked. With it on, there are up to 2 changes a second, Auto pulses with the
beat, and the ⚡ modes run.

<table>
<tr>
<td width="50%"><img src="docs/screenshots/driving-speed.png" alt="Driving, Speed: the range and this drive, in the light's colours"></td>
<td width="50%"><img src="docs/screenshots/music-christmas.png" alt="Music, Christmas: snow on the screen and the lit bulbs"></td>
</tr>
<tr>
<td><img src="docs/screenshots/effects-breathe.png" alt="Effects, Breathe, with two colours"></td>
<td><img src="docs/screenshots/music-auto-day.png" alt="Music, Auto by day, with Fast light changes on"></td>
</tr>
</table>

<details>
<summary>More screenshots</summary>

<img src="docs/screenshots/effects-rainbow.png" alt="Effects, Rainbow" width="100%">
<img src="docs/screenshots/settings.png" alt="Settings" width="100%">
<img src="docs/screenshots/settings-appearance.png" alt="Settings, with the highlight colour following the light" width="100%">

</details>

## Cars

For Kia and Hyundai cars with a **Gen5W navigation head unit** and **ambient lighting whose colour you can choose** in the
car's settings. The Power and Efficiency modes read the electric motors, so they're for electric cars. Where the doors have
a separate lower light, as in the Ioniq 6, both lights show the same colour.

| Playing from | Music | Album art |
|---|---|---|
| CarPlay, wired or wireless | Yes | Yes |
| Android Auto | Built in | Built in |
| USB, Bluetooth, apps on the head unit | Built in | Optional |
| AM/FM, SiriusXM | No | No |

### How is it in your car?

Please post a report in [Issues](../../issues), whether it works or not. While parked, run
**Settings > Lamp check and report**, then include:

- the report: the text from the QR code, or the file it saves to a USB drive
- your car's model, year and country
- what was playing, and what the light did

## Install

Remove any other lighting mod first, and pick **one** route: HMG-API or NEMESIS, never both.

### With HMG-API

You need [HMG-API](https://github.com/Open-HMG/HMG-API) 1.0.0 or later (1.1.0 or later if you also have NEMESIS 1.17 or
later), and a FAT32 USB drive.

1. Unzip `ambient-plus-v0.1.1-hmgapi-usb.zip` from [Releases](../../releases) onto the top level of the
   drive.
2. Park, turn **ADB over USB** off, and plug the drive in.
3. Install Ambient+ from HMG-API's updates page, apply, and restart the head unit when asked.
4. Open the **Ambient+** tile and run **Settings > Lamp check and report**. Then play something.

For album art over wireless CarPlay, turn on **Song, artist and album art** in the wireless CarPlay mod.
Updating? See [If an earlier Ambient+ is installed](docs/GUIDE.md#if-an-earlier-ambient-is-installed).

### With NEMESIS

It's for the Kia EV6 and Niro EV (2023), and Hyundai Ioniq 5 and Ioniq 6, from the US or Canada, and the Ioniq 6 from
Singapore, with NEMESIS 1.17.2 or later and no HMG-API. Unzip `ambient-plus-v0.1.1-nemesis-usb.zip` onto a FAT32 USB
drive, plug it in and confirm, then open Ambient+ from **NEMESIS Manager > My Packages**.
[Step by step](docs/GUIDE.md#through-nemesis-from-usb)

## What it does to your car

- **Adds** an app and a small service. None of the car's own files are changed. With HMG-API, small hooks in the CarPlay
  and Android Auto apps read the album cover, and only read.
- **Reads** the sound that's playing, the album cover, your speed, the speed limit your car shows, whether you're in Park,
  the accelerator, and the motor's power and energy. It uses no microphone.
- **Controls** the ambient light, and nothing else. If HMG-API has another lighting mod, Ambient+ leaves the light alone
  and tells you.
- **To stop it,** use the switch at the top left of the app. **To remove it,** use HMG-API or NEMESIS Manager.

Ambient+ is unofficial. Use it at your own risk, and set it up while parked.

## Get help

Run **Settings > Lamp check and report**, parked: it tests the light and makes a report to scan with your phone or save
to USB. Then check [common problems](docs/GUIDE.md#problems). If yours isn't there, post the
[report](docs/GUIDE.md#reporting-a-problem) in [Issues](../../issues).

## More

- **[Guide](docs/GUIDE.md):** every mode and setting, common problems, and removing it
- **[Building from source](docs/BUILDING.md)**

## License

[GPL-3.0-or-later](LICENSE). Ambient+ includes tinyalsa and stb_image under their own licenses ([NOTICE](NOTICE)), and
each release comes with its source code.

Kia, Hyundai, CarPlay and Android Auto are trademarks of their owners, who don't make or endorse Ambient+.
