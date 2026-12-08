Sentiment
=========

Sentiment keeps the last minutes of your screen and sound in memory, so a
button press saves the moment that just happened as a clip. It can also record.

Starting it
-----------
1. Unzip the whole folder somewhere you want to keep it (not inside the zip,
   and not the Downloads folder if you clean that out).
2. Run  bin\64bit\sentiment-launcher.exe
   A dot appears in the notification area (near the clock). Click it for the
   menu: save clip, record, choose the display and audio, and Exit.

Windows may say it "protected your PC" because the program is new and not
signed. Choose "More info", then "Run anyway".

What you need
-------------
- Windows 10 (version 2004 or newer) or Windows 11, 64-bit.
- A graphics driver from your GPU maker (AMD, NVIDIA or Intel) for hardware
  encoding. Without one it still works, with software encoding that uses more
  of the processor.
Nothing else needs installing: FFmpeg and the other libraries are in this folder.

Where things are
----------------
- Clips and recordings: Videos\Sentiment
- Settings and logs: %LOCALAPPDATA%\Sentiment (the menu opens them for you)

Updating and removing
---------------------
- To update: choose Exit in the menu, then unzip the new version over the old
  folder (or into a new one). Your settings and clips are kept.
- To remove: turn off "Start at login" in the menu, choose Exit, and delete
  this folder. Delete the two folders above too if you want no trace.

Licenses and source code
------------------------
Sentiment is free software. This package as a whole is under the GNU General
Public License, version 3 or later, because it includes FFmpeg built that way.
Sentiment's own code is GPL-2.0-or-later.

  LICENSE                   Sentiment's license
  THIRD-PARTY-NOTICES.txt   everything else that is in this folder, and its license
  licenses\                 the license texts
  SOURCE.txt                where to get the source code of all of it

Project page: https://github.com/EdisonLing/sentiment-engine
