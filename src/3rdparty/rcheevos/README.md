rcheevos 12.5.0 (https://github.com/RetroAchievements/rcheevos), MIT license.

Only the parts needed to evaluate achievement definitions locally:
- src/rcheevos: the runtime (conditions, triggers, memory references), without
  rc_validate.c (checks sets while making them) and runtime_progress.c (keeps
  progress in savestates)
- src/rapi/rc_api_common.c, rc_api_runtime.c: parsing of the achievement set
  JSON (no network code)
- src/rhash/md5.c: MD5, used by the above

The files are unmodified; rcheevos.cc compiles them as C++.
