# The sound engine of iw5sp.exe (x64)

Read from the executable on 2026-12-27 (static only; nothing here has been called by us yet). Addresses are of the current build and for orientation: resolve by signature.

**The recompile mixes with XAudio2, voices and X3DAudio included.** Miles is gone. A sound in memory is plain PCM behind a WAVEFORMATEX.

## Playing

`140274100` plays an alias: (alias, second alias to blend with, blend 0..1, volume scale, pitch scale, entity, origin[3], int* voice out, param, char, float 1.0, param, depth 0). `140273fd0` is the
short form: (alias, entity, origin, param, param). It returns a handle, 0 for a looping sound, 0xffffffff when nothing was played. Entity 0xffff = none, 0x7fe = the world. The signature is
`kPlaySoundAliasSignature` in `analog_input_hooks_x64.cpp`.

Alias (`snd_alias_t`, 0x98 bytes): +0x28 sound file, +0x30 sequence, +0x34/+0x38 volume min/max, +0x3c volume group, +0x40/+0x44 pitch min/max, +0x48/+0x4c distance min/max, +0x54 flags, +0x58 priority,
+0x78 falloff curve, +0x90 speaker map. Flags: bit 0 loops; bit 5 starts at a random place; bit 6 only outside its smallest distance; bits 7-8 kind (1 from memory, 2 streamed); bits 9-14 channel.
Volume = channel x scale x group x master (`14026fbd0`).

A sound file of kind 1 points (+8) at a `LoadedSound`: name, then at +8 the WAVEFORMATEX (format, channels, rate at +0xc, bytes a second, block align at +0x14, bits), +0x20 bytes, +0x38 the samples.

## Voices

Three ranges in one table of 0x130-byte entries at `1425bfb30`: 0..13 flat (count `1425c4270`), 14..45 in space (`1425c4274`), 46.. streamed (`1425c4278`). Entry: +0x00 kind of state, +0x0c entity, +0x10 channel,
+0x20 handle, +0xc8 alias, +0xd0 second alias, +0xf0..0xf8 offset from the entity. **`1443f6f28` is the table of the `IXAudio2SourceVoice` pointers**, same index. `14030edc0` opens a voice (format, volume, pitch, sends,
one buffer: end of stream, looped 255 times when the alias loops); `14030f150` stops and frees one; `14030e740` works out where one is (X3DAudio) every frame from its entity.

So whoever plays an alias and asks for the voice index can put buffers of their own on that voice (an intro, then a loop without a gap, from any place in it), and the engine still does volume, place, reverb and
the player's sound settings.
