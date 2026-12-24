# Recomp Achievements

The library a port reports its achievements to RecompLauncher with (`rl_achievements.h`). Started without that launcher every call does nothing.

From github.com/elripalda/RecompAchievements commit 493eca8 (v1.2.0), Copyright (c) 2026 Ripalda, Recomp Achievements License 1.0 (`LICENSE`: free for any
game). `third_party/rcheevos` and `third_party/cjson` are MIT, with their licences beside them. The files are not changed; left out are the
RetroAchievements client, the tests and the samples. `../rl_achievements_build.c` compiles it as one unit. The Xbox 360 kit's `runtime/xb_achieve.c` uses it.
