# Mixed Russian / English offline speech fixture

`mixed-ru-en-firefox.pcm` is signed 16-bit little-endian, mono, 16000 Hz.
It contains 203154 bytes (6.3485625 seconds); SHA-256:
`83f52e25869dba3ea6f95a84a2052fdac26b0923b0e63a4fa69a89f425908309`.

The following separate language fragments were synthesized offline, then joined:

1. Russian: `Джарвис, открой`
2. English: `Firefox`
3. Russian: `и найди документацию по`
4. English: `Nix OS`

Russian fragments use the project's existing pinned Piper `ru_RU-denis-medium`
model (model card: CC0), with Piper 1.4.2. English fragments use eSpeak NG
1.52.0.1 (`en-us`, speed 145). Each fragment was converted with FFmpeg to 16 kHz
mono PCM, trimmed to amplitude >350 with 50 ms padding, and joined with 50 ms
silence. The whole recording has 200 ms leading and 1.2 seconds trailing silence.
The end of the final padded speech fragment is at 5.1485625 seconds.

This synthetic fixture was generated for Dev Island's offline recognition tests;
its generated audio is dedicated to the public domain under CC0-1.0. It is not a
human voice recording, a real microphone measurement, or a guarantee of accuracy
for all speakers. The different English synthesizer deliberately tests spoken
English words rather than substituting Russian transliterations.
