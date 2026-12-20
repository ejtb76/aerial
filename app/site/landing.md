# AERIAL

AERIAL turns the M-VAVE FM-1 into a synth that the Wi-Fi in the air plays. The FM-1's Wi-Fi receiver listens to one
channel and counts what it hears: traffic, the router's signal, radio energy that is not a frame, how busy the channel
is, bad frames. Through a mod matrix of eight slots those readings choose the notes, in a scale or a chord and on the
steps of a clock, and move the filter, the noise, the crackle, the gaps and the effects. Press a key for the root;
AERIAL plays.

![AERIAL: the name in rings of dots, spreading out like waves](img/splash.png "AERIAL")

This is version {{VERSION}}. You install it at your own risk, and the installer can put M-VAVE's own firmware back.
AERIAL only listens to Wi-Fi: it never joins a network and sends nothing over the air.

![AERIAL's landing page: the sound as a landscape of points, drifting away](img/screen.png "AERIAL on the FM-1's screen")

- [Try it in the browser](emu/). It runs the same code as the FM-1, with a made-up air instead of the real one.
- [Install](install/) it from Chrome or Edge, with the FM-1 connected by USB.
- The [README](https://github.com/ejtb76/aerial#readme) explains the sources, the matrix, the steps, the pages and the
  presets.
- [Download {{PKG}}](firmware/{{PKG}}) to use the command-line installer: `python3 base/tools/fm1_install.py {{PKG}}`.
- The [source](https://github.com/ejtb76/aerial) is under GPL-3.0. It's built on fm1-base and felucca-bsp, which come
  from Felucca by Leo Kuroshita, Hügelton Instruments, and fm1-base's own Bluetooth and Wi-Fi stacks from Optimist by
  Henri David. Every sound is synthesized.

M-VAVE and FM-1 are trademarks of their owners. AERIAL is not affiliated with M-VAVE.
