# RetroAchievements in openMSX (experimental)

[RetroAchievements](https://retroachievements.org) has achievement sets for
many MSX games: goals in a game, such as "finish pyramid 1" or "find the
arrow". openMSX can detect these achievements while you play. This is an
experiment and still incomplete (see below).

openMSX only detects achievements on your own computer. Nothing is sent to
RetroAchievements: your unlocks do not appear on the website.

## 1. Get the achievement sets

The sets have to be downloaded with a (free) RetroAchievements account.
Create one on https://retroachievements.org, then run the helper script
(Python 3, no extra modules needed) on your game files or on a directory with
game files:

    python3 ra_fetch.py "King's Valley.rom" ~/msx/games

The first time it asks for your RetroAchievements username and password. It
only keeps the login token that RetroAchievements returns, in
`persistent/achievements/login.txt` in your openMSX user directory
(`~/.openMSX` or, on Windows, `Documents\openMSX`).

For each game it computes the MD5 by which RetroAchievements recognises MSX
games (rom, mx1, mx2, ri, dsk and cas files, also inside zip or gz files) and
saves the set as `share/achievements/<md5>.json` in your openMSX user
directory. Only exactly the dumps that RetroAchievements knows are recognised:
the game page on the website lists the supported files.

## 2. Play

Switch on achievements in the console (F10):

    achievements autoload

From then on openMSX loads the right set for the inserted game (cartridge,
disk or cassette), now and each time the MSX boots, so also after inserting
another game and resetting. To always have it on, start openMSX with
`-command "achievements autoload"`.

You can also load a set by hand:

    achievements load ~/.openMSX/share/achievements/<md5>.json

Use the machine "RetroAchievements MSX2+" (`-machine RetroAchievements_MSX2+`):
it is like the machine of blueMSX on which the sets are made (an MSX2+ with
512kB RAM, filled with 0xFF at power on). Many sets also work on other machines,
also on those without a memory mapper, but some depend on these details.

When you unlock an achievement, a message appears on the screen. Other
commands:

    achievements status    how many achievements are unlocked
    achievements list      all achievements: id, state, points, title, description
    achievements unload    stop detecting achievements (also stops autoload)

Unlocked achievements are kept in `persistent/achievements/<game id>.txt`
and are still unlocked the next time you load the set. Progress towards an
achievement is not kept: after a rewind or loading a savestate it starts from
zero, and the set has to be loaded again (with autoload: after the next boot).

## Not yet supported

- A window with all achievements and their progress.
