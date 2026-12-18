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
- Troubleshoot: Inspect Body Physics tab: who moves this body part (CBPC / SMP / collision, which file wins) + 6 second on/off tests.
- SMP Lab: tune one SMP xml (e.g. the soft schlong) with sliders, live on your character, then bake it into an empty output mod for SPS and every NPC. Ships a stable 6/6 schlong base.
- Troubleshoot: trembling meter with SMP A/B test, physics file analyzer (SPS 5/6, light bones + heavy damping), FSMP settings, setup checks (SMPFixes, CBPC aliases with spaces, double-mapped nodes), Diagnose.txt.
- CBPC is only reloaded when an NBCPP file really changed (no twitch on every apply).
- Shape mode: measures each character's body (mesh + weight + RaceMenu morphs, any body / body changer) and blends a small and a large preset per zone (breasts, butt, belly, thighs, schlong) - CBPC through bounce interpolation, SMP per character. Auto or manual thresholds, adjustable steps, emergency mapping per body file. Does not need any other shape mod.
- Adaptive collision: CBPC collision spheres fitted per bone to each character's real body (mesh + morphs + weight, against the race's normal body), or scaled by zone size.
- Troubleshoot: Self Tests tab: PASS / WARN / FAIL / NOT USED for every part on your mod list (SelfTest.txt), plus live tests that undo themselves (CBPC / SMP / collision off, shape small / large, Ultra, 3BA switch, reset, trembling).
- GT Softbody: checks, GT preset per character / race, SMP Lab profile for the GT body, GT Ultra on/off per character (runtime skin, no plugin edits), reset-physics and Ultra hotkeys.
- OStim (only when installed, off by default): keep CBPC with scene presets, switch 3BA to SMP, or do nothing; optional GT Ultra during scenes.
- Quick distribute (1.4): physics for whole groups (everyone, females, males, named NPCs, current followers, player, race, custom filters) with a low end and a high end preset per body part, blended by weight (CBPC interpolation) or by the measured body in steps; priorities, preview ("N get it, M change"), Distribute now button / hotkey / optional interval, one CBPC reload per distribution.
- Performance tab (1.4): Low / Medium / High / Unlimited / Custom; work budget per frame, SMP updates per second, SMP only for player + followers / radius / nearest N, distance culling of CBPC and SMP with a margin, pauses while loading / in menus / in combat, memory options, live statistics.
- Backups (1.4): automatic and manual snapshots of NBCPP's settings and generated files in the output mod (identical ones skipped, keep newest N), restore with preview and a safety backup first, settings profiles export / import, export archive.
- Notifications (1.4): optional top-left messages per type (preset + source, shape step, adaptive collision, culling, OStim, GT, reloads, distribute, backups, errors), for you / followers / everyone, rate limited and bundled.
- Advanced Distribute Preset Rules tab: "+" dropdowns with the races, factions, keywords, nearby NPCs and actor bases in your game (free typing still works).
- Tabs in the order you use them: Dashboard, Assign NPC Preset Directly, Simple Distribute Presets, Advanced Distribute Preset Rules, Edit CBPC Presets, Adaptive Physics to Shape, SMP Editor, Softbody and OStim, three Troubleshoot tabs, Performance, Backups, Settings, Help. "Show advanced settings" on the Dashboard (off by default) hides the advanced options until you need them.
- Engine per region (1.5): the Assign NPC Preset Directly tab shows which engine moves each region (CBPC / SMP / both / none); per character and region Auto / CBPC only / SMP only / Off (runtime, no file edits; SPS keeps the schlong); a separate SMP preset per region.
- Futa (1.5): female characters with schlong bones are detected; rules and Quick distribute groups can filter "futa only" / "no futa". "Genitals" is shown as "Schlong (Genitals)".
- Dashboard with status lamps for every optional mod; everything optional is detected and switched off when missing.
- Global on/off (menu, console, optional hotkey), console commands, export / import of presets, rule packs.
- Never edits other mods' files. All user data is in separate files and survives updates.

### New in 1.8
- New menu (default): pages grouped by what you want to do - Start (Quick Setup, People, Live Preview Panel, Overview), Groups, Fine-tune, Fix Problems, More. The old tab list stays available: Menu New | Classic at the top of the main pages. Both menus have Simple | Advanced; every 1.7 feature is still there.
- Preset lists: Standard 9 (max 9 per body part, 3 recommended on top, the rest folded away) or All shipped. The lists are in NBCPP.ini [Standard]; your own presets are always listed.
- Quick Setup: three steps - other physics mods, one look for everyone (3 recommended looks + more, or per body part), and "bigger bodies, more physics" (measured body, small > large preset). Writes one Quick distribute group "Quick setup" and distributes once. No random distribution, nothing on a timer.
- Live preview panel: a SKSE Menu Framework window that does not pause the game. Pick an NPC, play an animation on it (vanilla idles plus every installed FNIS pose / idle pack such as GSPoses, found automatically; search and < > to step through poses), click presets, tune Bounce / Softness / Calm down (or every slider), save as your own preset, undo, back to before the panel. Open it from the menu (green button) or with an optional hotkey; a mouse key (Left Alt) switches the mouse between panel and game.
- Other physics mods: NBCPP steps aside for body parts another physics mod takes over (no CBPC, collision or SMP values for those parts, shape mode leaves them alone). Through a file NBCPP/Yield/<Mod>.ini (the menu makes it) or an SKSE message ('NBCY' / 'NBCR', see Yield/README_Yield.txt). Not tied to one mod.
- Console: nbcpp live, nbcpp yield.

## Requirements
- SKSE, Address Library, CBPC 1.8.0+ (CBP Physics)
- Optional: SKSE Menu Framework (in-game menu), Faster HDT-SMP with DynamicHDT (SMP part), RaceMenu (body morph rules, shape mode morphs), CBPC with bounce interpolation (shape mode / scene CBPC), GT Softbody, OStim, 3BA (scene SMP switch), SPS

## Files
| File | Written by NBCPP | Survives updates |
|---|---|---|
| SKSE/Plugins/NBCPP.ini | never | replaced by updates |
| NBCPP/Presets/*, NBCPP/Rules/*.json, NBCPP/Help/* | never | replaced by updates |
| NBCPP/Settings.ini, Shape.ini, Integrations.ini, Distribute.ini, Performance.ini, Notify.ini, Backup.ini, UserPresets/, UserRules.json, ManagedNPCs.json | yes | yes |
| NBCPP/DistributeActive.ini, NBCPP/DistributeBody.ini | when you distribute | yes |
| NBCPP/EngineOverrides.ini, NBCPP/Futa.ini | engine choices / found futa characters | yes |
| <your output folder>/NBCPP_Backups/, NBCPP_Profiles/, NBCPP_Exports/ | backups / profiles / export copies | yes |
| CBPCBounceinterpolationconfig_NBCPP_*.txt | yes (regenerated) | regenerated |
| NBCPP/SelfTest.txt, NBCPP/Diagnose.txt | when you ask | regenerated |
| CBPConfig_NBCPP_*.txt, CBPCollisionConfig_NBCPP_*.txt, NBCPP/SMP/, NBCPP/Live/ | yes (regenerated) | regenerated |
| NBCPP/SmpBases/NBCPP_* (shipped), NBCPP/SmpBases/*_original_*.xml, NBCPP/SmpLab/*.ini | shipped / yours | yes |
| <your output folder>/SKSE/Plugins/hdtSkinnedMeshConfigs/*.xml | only when you press Bake | yes |

Every generated file starts with an NBCPP marker; files without it are never changed or deleted.

## Build
GitHub Actions (.github/workflows/build.yml) builds with xmake + CommonLibSSE-NG and uploads the ready mod folder as artifact `NBCPP`.
