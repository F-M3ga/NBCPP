# NBCPP - NPC Body and Collision Physics Presets

SKSE plugin for Skyrim SE / AE (CommonLibSSE-NG) that gives every NPC its own body physics presets:
CBPC bounce, CBPC collision and Faster HDT-SMP, per body region (Breasts, Butt, Belly, Legs, Genitals, Vagina, Hands, or your own).

## Features
- Per NPC presets, mixable per region; rules for groups (sex, race, faction, keyword, follower, unique, weight, optional BodySlide morph).
- Presets as exact values, +/- your normal value, or x your normal value (works with any body / CBPC setup).
- Simple mode (sliders) and advanced mode (every CBPC parameter, part selectors, X/Y/Z link, left/right mirror).
- Clothing aware via CBPC's clothed / light / heavy armor amplitudes.
- Collision presets (scaled copies of your collision configs, per NPC).
- SMP presets (adjusted copies of the physics xml, per NPC, via DynamicHDT).
- Inspect tab: who moves this body part (CBPC / SMP / collision, which file wins) + 6 second on/off tests.
- SMP Lab: tune one SMP xml (e.g. the soft schlong) with sliders, live on your character, then bake it into an empty output mod for SPS and every NPC. Ships a stable 6/6 schlong base.
- Troubleshoot: trembling meter with SMP A/B test, physics file analyzer (SPS 5/6, light bones + heavy damping), FSMP settings, setup checks (SMPFixes, CBPC aliases with spaces, double-mapped nodes), Diagnose.txt.
- CBPC is only reloaded when an NBCPP file really changed (no twitch on every apply).
- Global on/off (menu, console, optional hotkey), console commands, export / import of presets, rule packs.
- Never edits other mods' files. All user data is in separate files and survives updates.

## Requirements
- SKSE, Address Library, CBPC 1.8.0+ (CBP Physics)
- Optional: SKSE Menu Framework (in-game menu), Faster HDT-SMP with DynamicHDT (SMP part), RaceMenu (body morph rules)

## Files
| File | Written by NBCPP | Survives updates |
|---|---|---|
| SKSE/Plugins/NBCPP.ini | never | replaced by updates |
| NBCPP/Presets/*, NBCPP/Rules/*.json, NBCPP/Help/* | never | replaced by updates |
| NBCPP/Settings.ini, UserPresets/, UserRules.json, ManagedNPCs.json | yes | yes |
| CBPConfig_NBCPP_*.txt, CBPCollisionConfig_NBCPP_*.txt, NBCPP/SMP/, NBCPP/Live/ | yes (regenerated) | regenerated |
| NBCPP/SmpBases/NBCPP_* (shipped), NBCPP/SmpBases/*_original_*.xml, NBCPP/SmpLab/*.ini | shipped / yours | yes |
| <your output folder>/SKSE/Plugins/hdtSkinnedMeshConfigs/*.xml | only when you press Bake | yes |

Every generated file starts with an NBCPP marker; files without it are never changed or deleted.

## Build
GitHub Actions (.github/workflows/build.yml) builds with xmake + CommonLibSSE-NG and uploads the ready mod folder as artifact `NBCPP`.
