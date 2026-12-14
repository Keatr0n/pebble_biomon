# Store listing

**Name:** Biomon
**Category:** Health & Fitness (`health` for `pebble publish --category`)
**Source:** https://github.com/Keatr0n/pebble_biomon
**Platforms:** emery (Pebble Time 2), gabbro (Pebble Round 2)

## Description

Biomon is a health tracker that turns your Pebble into a video game HUD. You can pick between Subnautica, Rust and Cyberpunk 2077 styles.

It keeps track of:
- Heart rate, HRV, steps and sleep
- Stress (scored against your own HRV, so it needs a couple of days of wear before it kicks in)
- Energy, which charges back up while you sleep and drains with activity and stress
- Water and food, which drain through the day and buzz you when they get low (STARVING just means you haven't logged anything in a while, not that you're actually starving)

Logging a meal or a drink is a quick menu on the watch, and it'll suggest a size that tops the bar back up. You can also set how active you are and whether you're trying to lose or gain weight.

HRV can be turned off in the settings if you want to save battery, it'll just use your heart rate instead.
All the settings are on the watch (hold select), no phone needed.
Only works on the Pebble Time 2 and Pebble Round 2 for now.

DISCLAIMER: THIS IS A TOY, NOT A MEDICAL DEVICE. NOTHING IN HERE IS HEALTH, MEDICAL OR NUTRITION ADVICE, AND ALL THE NUMBERS ARE ROUGH ESTIMATES. DON'T USE IT TO MAKE DECISIONS ABOUT YOUR HEALTH OR WHAT YOU EAT. IF YOU'RE TRYING TO CHANGE YOUR WEIGHT OR ARE WORRIED ABOUT YOUR HEALTH, TALK TO A DOCTOR OR DIETITIAN.
THIS WAS ALSO COMPLETELY VIBED, THERE WILL BE BUGS.

## Release notes (1.0.0)

None, it's the first release.

## Assets

| File | Size | Used for |
| --- | --- | --- |
| `icon_large.png` | 144x144 | Store icon |
| `icon_small.png` | 80x80 | Store list icon |
| `banner.png` | 720x320 | Header image, uploaded in the [dashboard](https://appstore-api.repebble.com/dashboard) since `pebble publish` can't |
| `../resources/images/menu_icon.png` | 25x25 | Launcher icon, built into the app |
| `../screenshots/*_d1.png` to `*_d4.png` | per platform | Screenshots: d1 a good day, d2 everything in the red, d3 drinks, d4 food. The store gets each look's d1, plus Subnautica's d2 and Cyberpunk's d4 |

`python3 store/make_assets.py` redraws the icons and the banner (it needs Pillow). The banner is made from the screenshots, which are retaken with `BIOMON_DEMO` builds in the emulator.
