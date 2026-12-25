# How others got big games onto the Switch 2

Collected on 2026-12-25 by a research agent; its statements weren't all checked again here. **Digital Foundry's own pages refuse
automated readers, so everything from them is second-hand**, from articles that sum up their videos. (T) = the source's own text
was read. What it could mean for this project is in `ideas.md`.

## What they cut

| Game | Resolution inside, handheld | Rate | What was reduced |
|---|---|---|---|
| [Cyberpunk 2077](https://nintendoeverything.com/cyberpunk-2077-switch-2-frame-rate-resolution/) | 450–810p, or 360–720p for speed | the expansion struggles | crowds about as on PS4, outdoor shadows worse than there |
| [AC Shadows](https://nintendoeverything.com/assassins-creed-shadows-nintendo-switch-2-tech-analysis-including-frame-rate-and-resolution/) | about 480p | 30, dips in Kyoto | coarser shadows that end earlier, bushes and grass removed, [fewer people](https://www.ubisoft.com/en-us/game/assassins-creed/news/3eHpj3aktX4nWY150OEHJL/assassins-creed-shadows-deep-dive-into-the-nintendo-switch-2-system-port) |
| [FF VII Rebirth](https://nintendoeverything.com/?p=915117) | 380–756p | 30, drops into the 20s | shadow distance, simpler models, plants, fog; far people stand still |
| [Star Wars Outlaws](https://nintendoeverything.com/star-wars-outlaws-frame-rate-resolution-switch-2/) | 540p | – | blockier shadows, fewer plants, in handheld a shorter view |
| [Pragmata](https://nintendoeverything.com/pragmata-frame-rate-resolution/) | 360p | 30s to 50s, open | many things cast no shadow, some lamps neither; hardly any ambient occlusion |
| [RE Requiem](https://nintendoeverything.com/resident-evil-requiem-frame-rate-resolution/) | 360p | 60 wanted, at worst 25 | simpler hair and models, coarser fog |
| [Indiana Jones](https://nintendoeverything.com/indiana-jones-and-the-great-circle-nintendo-switch-2-tech-analysis-including-frame-rate-and-resolution/) | 360–720p | – | variable rate shading; in handheld simpler models |
| [Elden Ring](https://www.nintendolife.com/news/2026/09/video-digital-foundry-delivers-its-tech-review-for-elden-ring-on-switch-2) | 432–864p | 30 to 35, capped at 40 | nothing specific found |
| [Witcher 3, Switch 1](https://www.videogameschronicle.com/features/interviews/the-secrets-of-witcher-3s-lavish-switch-port/) (T) | up to 540p | 30, dips into the 20s | fewer shadow cascades, people drawn 20% less far; still and moving shadows kept apart |

What recurs: shorter or coarser shadows with fewer things in them; simpler models earlier; 360 to 540p inside; coarser fog and
ambient occlusion; far people fewer or updated less often.

## How they did it

- **Triangles thrown away by a compute pass before drawing.** Doom Eternal (T): about 70% of the triangles go, up to 5 ms saved in
  dense scenes, platform not stated ([slides](https://advances.realtimerendering.com/s2020/RenderingDoomEternal.pdf)). Against it:
  AC Unity (T) gained less than 10% in the main picture, more in shadows
  ([slides](https://advances.realtimerendering.com/s2015/aaltonenhaar_siggraph2015_combined_final_footer_220dpi.pdf)).
- **Depth pass only with what hides a lot.** AC Unity (T) took the best 300 things; Pokémon Z-A does it on the Switch 2
  ([report](https://cgworld.jp/article/202609-cedec-pkmnza.html)).
- **Shadows of still things kept between frames**, moved along with the camera, only the new edges drawn (Insomniac (T),
  [slides](https://advances.realtimerendering.com/s2012/insomniac/Acton-CSM_Scrolling(Siggraph2012).pdf)).
- **People animated less often with distance** and only so many per frame: Rebirth (T)
  ([interview](https://automaton-media.com/en/interviews/final-fantasy-vii-rebirths-switch-2-port-was-built-around-what-to-preserve-not-what-to-cut/)).
  Removing them is risky: the Witcher port took out 30%, and testers found the cities empty.
- **Many small fixes for the processor**, better vector code and code laid out by profile: Rebirth and Dragon's Dogma 2 (T).
- **30 frames shown twice each**, so that the variable screen stays in its good range (Ubisoft).

## This game elsewhere

- PC, i9-12900K, Act 3: walking in circles cost about 20% against standing; the lowest settings gained only about 14%.
- PS5 at its release: down to 20 fps in Act 3 in both modes, so probably limited by the processor.
- Steam Deck: often 27 to 28 fps in Act 3, at worst 22; `DynamicCrowds` made no measurable difference. The native build, the one
  used here, was about 15% faster there than the Windows one.
- Larian's Patch 3 switched off far people with talk above their heads; Patch 5 added simpler far models for low model quality.

## Not found

Times per pass from any Switch 2 port, and technical talks by FromSoftware, Capcom (Pragmata) or MachineGames.
