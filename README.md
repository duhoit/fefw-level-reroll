# fefw-level-reroll

Level-Up Reroll for Fire Emblem: Fortune's Weave 1.1.0 on Lichii, without FEFW_RuntimePatcher, so it runs
alongside 60 FPS, BirdStar and TheaterStar. On the level-up screen, hold **ZL** and press **R** to reroll the
stat gains as often as you like, then confirm with **A**.

## How it works

The reroll logic is kybconnor's unmodified `reroll_plugin.nro`. A small loader, shipped as the extra code module
`exefs/subsdk9`, starts it and feeds it the controller state by redirecting three of the game's
`nn::hid::GetNpadState` imports. The game's code is not patched. While ZL is held the game does not see R, so the
level-up screen stays open between rerolls.

## Installation

1. Copy the folder `Level-Up Reroll (standalone)` to `%APPDATA%\lichii\load\04007EF01F8AE000\`.
2. In Lichii's add-ons, enable it and disable `FEFW_Reroll_Mod` and `FEFW_RuntimePatcher`.

Based on the Level-Up Reroll mod by [kybconnor](https://gamebanana.com/members/6118778).
