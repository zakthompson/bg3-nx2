# 002: No translator on the console

2026-12-24. All translation and linking happens on the computer; the console loads one finished file.

- **Why:** it starts faster, needs less memory, and each fault shows up while building instead of during play.
- **Cost:** every address the game can jump to must be known in advance. `switch` tables and C++ exception handlers are
  worked out by analysis; an address that was missed ends the program with a message that names it.
