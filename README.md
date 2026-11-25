# Bandpick

A Schwung MIDI FX for the Ableton Move that combines three guitar-playing engines into one
module, each switchable on its own:

| Engine | What it does |
| --- | --- |
| **Bandstrum** | Holds a chord and strums band-voiced voicings across six strings |
| **Guitar Pick** | Re-picks held chord notes in an editable 8-step pattern (notes ring) |
| **Tremarm** | Tremolo arm: pressure-driven pitch dive plus a glide back to centre |

`BOUT`/`TREM`/`CHORD` switches let you use any combination — full-band strums, picked arpeggios,
arm dips, or all three at once.

## Install

Copy the module to the Move's Schwung MIDI FX folder:

```sh
bandpick/dist/bandpick/{dsp.so,module.json,help.json} \
  → move.local:/data/UserData/schwung/modules/midi_fx/bandpick/
chmod 755 dsp.so
```

It then appears in the Schwung module browser and at `http://move.local:7700/modules/bandpick`.
Reload the module after replacing `dsp.so`.

## Build

Needs Docker (aarch64 cross-compiler image, no credentials):

```sh
bash bandpick/build.sh        # → bandpick/dist/bandpick-module.tar.gz
```

## Layout

```
bandpick/bandpick.c        the whole module: DSP, params, MIDI wiring
bandpick/module.json       params, UI hierarchy (6 pages), defaults
bandpick/help.json         on-device help text
bandpick/voicings.h        band/chord voicing tables
bandpick/host/             host ABI headers (midi_fx_api_v1.h, plugin_api_v1.h)
legacy/guitar_pick/        the original standalone Guitar Pick module, kept for reference
```

## Notes

- The host infers a **momentary trigger** for any two-state param whose name contains one of its
  verbs (`arm`, `clear`, `reset`, `fire`, `save`, `capture`, …). Name boolean params accordingly —
  that is why the arm switch is called `Tremolo` and not `Tremolo Arm`.
- `legacy/guitar_pick/guitar_pick.c` builds the same way as Bandpick
  (`aarch64-linux-gnu-gcc -std=c11 -O2 -shared -fPIC guitar_pick.c -o dsp.so`); it has no
  Bandstrum or Tremarm.
