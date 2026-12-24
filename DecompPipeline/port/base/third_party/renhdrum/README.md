# RenHDrum's bridge

HD rumble and haptics for the controllers that have more than two motors: a DualSense's voice-coil haptics and adaptive triggers, a Switch Pro
Controller's HD Rumble, a Flydigi Apex 5's grips and force triggers, an Xbox pad's trigger motors.

From RenHDrum 0.8.1 (github.com/trzz1214/RenHDrum) with Flydigi Apex 5 support, fork victoria4dx/RenHDrum commit 18a043b. Copyright (c) 2026
Three-Dola, MIT OR Apache-2.0; the MIT text is `LICENSE-MIT`. The files are not changed, only headed with where they come from.

`base/haptics_renhdrum.c` compiles the bridge and is the only file that calls it; `base/haptics.c` is what a port uses. The bridge loads
`renhdrum.dll` from the exe's folder at run time. The DLL is not in this repository: a kit copies it there from its build settings (the Xbox 360
kit: `renhdrum_dll` in `config.local.json`, or `XB_RENHDRUM_DLL`). Without it every controller rumbles through SDL.
