# Changelog

## v0.5.0
- Fixed Eclipse GDR2 imports: preserve raw repeated press/release events instead of rejecting valid event streams.
- Fixed route persistence for imported GDR2 tapes containing repeated states.
- Added the exact user-supplied `FRAMEWINDOWTEST2.gdr2` bytes as a parser regression fixture.
- Default to measuring press windows only; releases remain replayed and can be measured via the Releases toggle.
- Fixed accelerated analysis to carry simulation-time backlog rather than dropping large render-frame deltas.
- Import summary now identifies the recording bot and reports when the GDR2 game-version field is unspecified.
