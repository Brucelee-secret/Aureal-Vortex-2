# Aureal 3D preference pane

This separate preference pane controls the AU8830 driver's SigmaTel STAC9708
AC'97 3D Wide setting. It finds the custom IOAudio control on the
`AuVortex2Engine` audio-engine service. The effect is analog-only; this starter
driver has no S/PDIF or microphone endpoint.

## Build on Mac OS X 10.6.8

1. Open `ControlPane/Aureal3D.xcodeproj` in Xcode 4.2.
2. Build the `Aureal3D` target for 32-bit Intel (`i386`). System Preferences
   on this installation is running in 32-bit mode, so the pane must contain an
   i386 slice. Keep the audio driver architecture unchanged.
3. Copy `Aureal3D.prefPane` from the build products into
   `~/Library/PreferencePanes/`.
4. Quit and reopen System Preferences, then open the Aureal 3D pane.

The checkbox starts enabled when the driver confirms the supported SigmaTel
codec and verifies the AC'97 register readback. If the codec differs or does
not accept the settings, the audio driver keeps PCM running and does not expose
the checkbox. If the pane cannot find the control, load the matching
`AuVortex2.kext` and click **Повторить поиск**. The setting controls the
codec's analog 3D enhancement; it is not the full Aureal A3D positional DSP.
Confirm audible on/off behavior on the AU8830 card.
