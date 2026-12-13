`jarvis-en.pcm` is synthetic speech generated for this project with espeak-ng
1.52.0.1 (English `en-us`, text `jarvis`) and converted by ffmpeg to 16000 Hz,
mono, signed16-bit little-endian PCM. It is not a recording of a person.

The actual-decoder regression appends silence and feeds these bytes through a
fake `arecord` process into the production microphone adapter and real Vosk.
It does not open a microphone or contact a service.
