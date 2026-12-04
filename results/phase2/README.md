# Phase 2 results

## 2.1 Bit-exact Q31 DSP library (host-tested, 2026-12-04)

`firmware/src/lib/q31.h` and `demod.h/.c` (mixer, power-of-two boxcar, sync
filter, 1-4 pole Q62 IIR) checked against the Python Q31 model's vectors.
`tests/test_pipeline.c` feeds `adc/phase/sin/cos.bin` from every pipeline case
in `sim/vectors/` in B = 64 blocks, all state carried across blocks, and
compares every stage. Bit mismatches / samples compared:

| Case | M | sync | order | x_in | mix_i | mix_q | dec_i | dec_q | x | y |
|---|---|---|---|---|---|---|---|---|---|---|
| basic_1k     | 16 | no  | 2 | 0/4096 | 0/4096 | 0/4096 | 0/256  | 0/256  | 0/256  | 0/256  |
| sync_1030    | -  | yes | 3 | 0/4096 | 0/4096 | 0/4096 | 0/41   | 0/41   | 0/41   | 0/41   |
| harm2_order4 | 8  | no  | 4 | 0/4096 | 0/4096 | 0/4096 | 0/512  | 0/512  | 0/512  | 0/512  |
| clip_edge    | 32 | no  | 1 | 0/4096 | 0/4096 | 0/4096 | 0/128  | 0/128  | 0/128  | 0/128  |
| q31_edges    | 1  | no  | 4 | 0/4096 | 0/4096 | 0/4096 | 0/4096 | 0/4096 | 0/4096 | 0/4096 |

Mutation check: adding one Q31 LSB to the IIR update gives 256-8192
mismatches per case; adding 1 to the sync-period sum gives 2 in sync_1030.

How run:
- Native (Strawberry gcc, Windows): `cmake --preset host; cmake --build --preset host; ctest --preset host` - 12/12 pass.
- ASan + UBSan (`-fsanitize=address,undefined -fno-sanitize-recover=all`, same
  warning flags + `-Werror`): gcc 15.2 in WSL Ubuntu, all 12 test programs
  compiled directly (no cmake in WSL) - 12/12 pass. CI runs the same via
  `cmake --preset host -DLOCKIN_SANITIZE=ON`.
- Target build: `demod.c` is in `LIB_SOURCES`, builds with `-Werror`, not yet
  called by the ISR (Phase 2.2).
- HIL regression after flashing this image: `python -m lockin_host hil --phase 2`
  13/13 pass, report in `hil/2026-12-04.md` (UID redacted).

Not verified on hardware: the DSP itself (nothing calls it on target yet).
