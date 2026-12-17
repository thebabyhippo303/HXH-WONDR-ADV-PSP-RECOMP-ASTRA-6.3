# Hunter × Hunter: Wonder Adventure · PSP to Linux

A timed native Linux port of the Japanese PSP game using [Nimbus Lifter Kit 07](https://github.com/thebabyhippo303/Nimbus-Lifter), [hashi-lib](https://github.com/thebabyhippo303/hashi-lib) and [Eye of Providence](https://github.com/thebabyhippo303/eye-of-providence).

**Clock started 2026-12-17 at 12:02:29 UTC.** The comparison milestone is 200 minutes, the recorded time for [Ultimate Ninja Impact](https://github.com/thebabyhippo303/UNI-PSP-RECOMP-DEEPSEEK1217).

## Progress

- **T+0 min** — Work started. The goal is a source-only port with a reproducible build, a graphical launcher and verified playable action. No gameplay claim yet.

Bring your own game disc image. The disc, extracted executable, generated translation, game assets, saves and credentials stay outside this repository.
- **T+3 min** — Verified the supplied NPJH-50624 disc, extracted its executable locally and built a native object with the unmodified Kit 07 PSP target. The lift reported 11,743 functions, 610,912 instructions and 238 imports. Runtime work follows.

## Check your disc

Run `python3 scripts/check_disc.py /path/to/game.iso` before building. It checks the volume size, disc ID and key file extents without writing to the image.

## License

Port source is distributed under GPL-3.0-or-later, following the Nimbus reference ports. External tools and game content retain their own terms.

## Native host

- **T+10 min** — Reached the Japanese title screen with original disc data. A 2,250-field diagnostic submitted 2,250 frames, with zero rejected submissions and zero GE memory faults. This is a boot result. Gameplay and sound are still being checked.

The host uses a Kit 07 object built locally from NPJH-50624. It implements the PSP services used at boot, including fixed pools, extended stacks, blocking mailbox receive, lightweight mutex callbacks and Audio Output2 timing. See [source credits](PROVENANCE.md).
- **T+15 min** — Verified controller-driven NEW GAME selection and the nickname prompt. The audio path now decodes the disc's ATRAC3 packets through FFmpeg (1,024 frames per packet) and produces nonzero stereo PCM on the Output2 channel. Tested with an ALSA null sink. This verifies PCM production, not listening quality.
