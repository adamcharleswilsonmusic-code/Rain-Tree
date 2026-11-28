# Rain Tree

An ambient plucked-string instrument for the M-VAVE FM-1. Each of eight flowering branches has a tuned string. A raindrop plucks it on impact. Some drops fall from an upper branch onto a lower one for a quieter answering note. The camera takes two minutes to orbit the tree, and loose petals and occasional leaves drift down in silence. The blossoms and leaves cycle through their hues in about 66 seconds, even when the rain is paused.

![Rain Tree on the FM-1 display at six points in the blossom color cycle](previews/Rain%20Tree%20-%20Blossom%20Hue%20Cycle.png)

[Download Rain Tree 1.3.13](releases/v1.3.13/rain-tree-1.3.13.fwsc?raw=true) · [Install on an FM-1](INSTALL.md) · [Quick-start guide](QUICKSTART.md) · [Watch the canopy change color](previews/Rain%20Tree%20-%20Canopy%20Hue%20Cycle.mp4)

Rain Tree is the new name for Cherry Rain. You can recall a blossom saved in Cherry Rain 1.3.12 with **ARP**.

## Quick start

On the tree screen, turn **PRESETS** to choose a voice, **SELECT** to pick a root, and **ALGORITHM** to choose a scale. **GLO** opens the note range and probabilities. **FX** opens Echo, Reverb, and Noise. Tap the same menu button again or tap **HOME** to return to the tree with your edits. **SAVE** stores the blossom. **ARP** recalls it.

## Playing

Each startup selects **Silk Bloom**. A new blossom plays in D major pentatonic. Turn **Rain** down to leave more space between plucks. At zero you can play the branches yourself. **Play** pauses or resumes the rainfall. A struck string can ring through the pause.

| Control | What you hear or see |
| --- | --- |
| Preset encoder | Choose Rain Resonator, Nylon Harp, Paper Koto, Cedar Marimba, Glass Dew, or Silk Bloom. The name appears as you turn. |
| Select encoder | Root note for the blossom. In FX, choose Echo, Reverb, or Noise. |
| Algorithm encoder | Major pentatonic, minor pentatonic, major, or natural minor |
| Knob 1 · Rain | Frequency of falling drops |
| Knob 2 · Warmth | Turn up to soften the attack. Above 66%, the brighter overtones recede further, with the darkest sound at 100%. |
| Knob 3 · Decay | How long the string rings |
| Knob 4 · Memory | How often the rain returns to a five-note phrase |
| FX button | Open the effects controls. Press again to return to Rain, Warmth, Decay, and Memory. |
| Knobs 1–4 on Echo | Mix, Time (65–800 ms), Feedback, and Filter (250–8,350 Hz). Lower Filter to soften each repeat. |
| Knobs 1–4 on Reverb | Mix, Decay (0.7–8 seconds), Damping, and Width. At zero Width the reverb is mono. Both effect mixes start at zero. |
| Knobs 1–4 on Noise | Mix sets the amount of rustle, and Tone takes it from dark to bright. Attack sets the time to peak, from 1 ms to 1 second. Decay sets how long it takes the rustle to fall 60 dB from its peak, from 12 ms to 4 seconds. Echo and Reverb process the burst along with the pluck. The default is 0% Mix, 40% Tone, 4 ms Attack, and 144 ms Decay. |
| Global button | Show or hide the pitch range and rain probabilities. |
| Knobs 1–4 on Global | Lowest, Highest, Low Prob, and High Prob. The probability controls set how often fresh drops choose the lower and upper halves of that range. With both at zero you can play the branches manually. |
| Keyboard | Eight groups of keys play the branches from low to high |
| USB or TRS MIDI input | Incoming notes select a tuned branch and strike it at the played velocity |
| Master | Headphone and USB audio level |
| SEL button | Show the current root and scale |
| Home | Return to the tree from either menu and dismiss any message. Your current edits stay active. |
| Save | Store the current blossom, including its sound, effects, and range. The screen shows **Blossom saved**. |
| ARP | Recall the last saved blossom and its sound. The screen shows **Blossom loaded**, or **No saved blossom** if the slot is empty. At startup, Rain Tree restores the settings and selects Silk Bloom. Recalling a version 1.0 blossom selects Rain Resonator. |

If SAVE displays **Storage in use**, the space reserved for your blossom already contains another instrument’s data. The current settings still work for this session.

## Building and tests

The build guide covers the compiler and SDK, a fresh-checkout firmware build, and the sound, display, controls, and installer tests. [Build and test Rain Tree](BUILDING.md)

## Credits and licensing

Dillon Bastan’s *Tree Tone* for Ableton Live inspired the idea of rain playing tuned branches. Rain Tree’s scene, sounds and controls were developed for the FM-1. [Read about Tree Tone](https://www.ableton.com/en/packs/inspired-nature/)

Rain Tree uses the Felucca FM-1 platform by Leo Kuroshita and Hügelton Instruments. Charles Vestal adapted that platform for X0X and FoMni, and ChanceTheMaker contributed the TRS MIDI input used by Rain Tree. [Third-party notices](THIRD_PARTY_NOTICES.md) · [GNU General Public License, version 3](LICENSE)
