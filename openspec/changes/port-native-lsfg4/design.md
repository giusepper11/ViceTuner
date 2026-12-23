## Context

The local LSFG kit has three verified NGP1 profiles. Flow 25 and 33 have 300 real passes and Flow 50 has 332. All use two history banks and one synthesis pass per added frame.

## Goals / Non-Goals

Keep package bytes and GPU allocations out of source control. Keep unrelated changes from the experimental branch out of this branch.

## Decisions

Use the FGNG GPU graph encoder. The caller retains immutable package storage and supplies a digest implementation. The recorder uses a two-place table ring and only one outstanding command stream. Keep the previous real image until its replacement is confirmed.

## Risks / Trade-offs

Lost GPU completion or a missing presentation confirmation can leave live references. Require drain before reclaiming those allocations. Host traces cannot establish console timing.

X3 reserves two distinct output surfaces. The first is also scratch for the real list. Both outputs share the analysis result. Deadline checks run before GPU work and before each generated presentation. The owner controls the display clock and provides monotonically increasing confirmation tags.

## Web integration

The web server borrows one stream on the owner thread. Read confirmed counters separately from saved preferences, reset rate sampling between sessions and retain the binding during drain. Keep the standard payload independent of the AGC library.
