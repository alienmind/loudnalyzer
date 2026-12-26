Loudnalyzer for @SYSTEM@, as a VST3, a VST2 and an app

Take the 64 bit ZIP for a 64 bit DAW, the 32 bit ZIP for a 32 bit DAW.
Install one of the two, then scan for plugins again:

VST3, try this first: copy the folder Loudnalyzer.vst3 into
C:\Program Files\Common Files\VST3
(a 32 bit DAW on 64 bit Windows: C:\Program Files (x86)\Common Files\VST3).

VST2, when your DAW does not find the VST3: remove Loudnalyzer.vst3 again and
copy Loudnalyzer.dll into the VST folder of your DAW. In FL Studio that is often
C:\Program Files\VstPlugins.

A project saved with one of them does not open with the other.

Without a DAW: Loudnalyzer.exe opens the WAV, AIFF or FLAC files of an album.
Put it where you like and start it. It needs no plugin.

Not found? Run loudnalyzer-diagnose.cmd and send the report. It changes and sends nothing.

This program comes with no warranty. It is under the GNU General Public License,
version 3: see LICENSE-GPLv3.txt.@AGPL@The source, with how to build it:
https://github.com/alienmind/loudnalyzer/tree/@COMMIT@

It contains @JUCE@, FST (GPLv3 or later), LAME 3.100 (LGPL)
and the Inter font (SIL Open Font License).

VST is a trademark of Steinberg Media Technologies GmbH.
