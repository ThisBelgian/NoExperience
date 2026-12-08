# No Experience (AE port)

Port of GLXRM's **No Experience** F4SE plugin to Fallout 4 1.11.x (Anniversary Edition). Block the XP the game gives you for the sources you choose, or give a fixed amount for them, in `GLXRM_NoExperience.ini`.

## How it works

The game gives the player XP through one function, `Actor::RewardExperience`. The original OG plugin redirected individual calls to it. This port hooks the function once and checks where each call came from:

* source set to `0` in `[EnableXP]`: the XP is dropped
* source has a number in `[FixedXP]`: exactly that much XP is given, with the game's own "direct" flag set, so Intelligence and other bonuses don't change it
* otherwise: vanilla
* a reward of 0 XP is the game checking for a level up when your XP lands exactly on the next level. It is never replaced by a fixed amount. With `bExactLevelUp = 1` in `[Fixes]` it becomes 0.01 XP, so the level up happens right away and the next level starts at 0 instead of waiting at full

### Fixed XP bonuses

Fixed XP normally ignores every XP bonus. `[FixedXPBonuses]` can let exactly three things raise it again, computed with the game's own rules:

* `bIntelligence`: + `fXPModMult` per point of Intelligence (vanilla 0.03 = 3%)
  * `bIntelligenceNoPenalty`: debuffs to Intelligence (Survival thirst and hunger, alcohol, withdrawal...) can't lower that bonus, only buffs count
* `bIdiotSavant`: (12 − Intelligence)% chance (minimum 1%) of 3x XP at rank 1 or 5x at rank 2+; rank 3 can also start 60 seconds of 3x kill XP
* `bGiftOfGab`: 2x XP for speech checks and discovering locations (Piper's companion perk)

**Everything else is exempt and never changes fixed XP:** Live & Love magazines (4, 7, 8), Lessons in Blood, Well Rested, Lover's Embrace, food and recipe buffs, difficulty, and any other perk, chem or effect. Sources without a fixed amount keep all their vanilla bonuses.

### Game settings

`[GameSettings]` can override the game's own XP settings. Empty means the game's value is kept, and clearing a line puts the game's value back on the next load.

* `fXPModMult`: XP bonus per point of Intelligence (vanilla 0.03 = +3% per point). The Intelligence bonus on fixed XP uses it too
* `iXPBase`: XP needed for level 2 (vanilla 200)
* `iXPBumpBase`: extra XP needed per level after that (vanilla 75)

Every call site is verified at startup. If one doesn't match (another game version, another mod), that source is left vanilla and the log says so.

### Unknown sources and logging

* `bUnknown` in `[EnableXP]`: XP from anywhere the mod doesn't recognise (other mods, sources not mapped yet). `0` blocks it as a safety net, `1` allows it. Either way the log names each one the first time, with its game address, so it can be added as a proper source.
* `bLogXP` in `[Debug]`: writes every XP reward to the log, with its source, the game's amount and the amount given.

## XP sources

| Setting | Source | AE |
|---|---|---|
| Construction | Crafting and cooking at any workbench | ✓ |
| Hacking | Terminals | ✓ |
| Kill | Kills | ✓ |
| Lockpicking | Locks | ✓ |
| LocationDiscovery | Discovering locations | ✓ |
| Quests | Quest stages | ✓ |
| RewardPlayerXPFunction | Papyrus `Game.RewardPlayerXP` | ✓ |
| SpeechChallenge | Speech checks | ✓ |
| Workshop | Building in workshop mode | ✓ |

## Requirements

* Fallout 4 1.11.x (Anniversary Edition). OG 1.10.163 uses the original plugin's addresses, verified at startup.
* F4SE and Address Library for F4SE Plugins

## Credits

* **GLXRM**: original No Experience plugin
* **ByteSix**: testing
* **ThisBelgian**: AE port, with AI assistance (Claude)
* Built on [jarari's multi-runtime CommonLibF4 fork](https://github.com/jarari/CommonLibF4) and [MinHook](https://github.com/TsudaKageyu/minhook)
