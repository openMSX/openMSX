openMSX-Japanese.ttf.gz
-----------------------
Hiragana, katakana and 20 kanji: those on the keys of Japanese MSX machines, and
a few others that openMSX shows. The GUI uses these characters when the selected
font doesn't have them.

This is a small part of the font 'M+ 1p medium', version 1.063, see
  https://mplus-fonts.osdn.jp
(Later versions of the M+ fonts have a different license.)

License:
  Copyright(c) 2017 M+ FONTS PROJECT

  This font is free software. Unlimited permission is granted to use, copy, and
  distribute it, with or without modification, either commercially or
  noncommercially. THIS FONT IS PROVIDED "AS IS" WITHOUT WARRANTY.

Created with this FontForge script (arguments: input and output .ttf file), and
then compressed with 'gzip -9n':

  # Kana and some kanji from M+ 1p medium, with less space above and below them.
  Open($1)
  SelectNone()
  SelectMore(0u3000, 0u3002)
  SelectMore(0u300C, 0u300D)
  SelectMore(0u3041, 0u3096)
  SelectMore(0u3099, 0u30FF)
  SelectMore(0u4E07)
  SelectMore(0u4E2D)
  SelectMore(0u5186)
  SelectMore(0u5206)
  SelectMore(0u5343)
  SelectMore(0u571F)
  SelectMore(0u5927)
  SelectMore(0u5C0F)
  SelectMore(0u5E74)
  SelectMore(0u65E5)
  SelectMore(0u6642)
  SelectMore(0u6708)
  SelectMore(0u6728)
  SelectMore(0u672C)
  SelectMore(0u6C34)
  SelectMore(0u706B)
  SelectMore(0u767E)
  SelectMore(0u79D2)
  SelectMore(0u8A9E)
  SelectMore(0u91D1)
  SelectInvert()
  Clear()
  RemoveAllKerns()
  SetFontNames("openMSX-Japanese", "openMSX Japanese", "openMSX Japanese", "Regular")
  SetTTFName(0x409, 5, "1.063, subset for openMSX")
  SetTTFName(0x409, 16, "")
  SetTTFName(0x409, 17, "")
  SetOS2Value("HHeadAscentIsOffset", 0)
  SetOS2Value("HHeadDescentIsOffset", 0)
  SetOS2Value("HHeadAscent", 880)
  SetOS2Value("HHeadDescent", -120)
  SetOS2Value("TypoAscentIsOffset", 0)
  SetOS2Value("TypoDescentIsOffset", 0)
  SetOS2Value("TypoAscent", 880)
  SetOS2Value("TypoDescent", -120)
  SetOS2Value("WinAscentIsOffset", 0)
  SetOS2Value("WinDescentIsOffset", 0)
  SetOS2Value("WinAscent", 880)
  SetOS2Value("WinDescent", 120)
  Generate($2, "", 0)
