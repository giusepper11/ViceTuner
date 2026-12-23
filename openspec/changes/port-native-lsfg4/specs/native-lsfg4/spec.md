## ADDED Requirements

### Requirement: Verified packs
The engine SHALL validate the selected Flow 25, 33 or 50 pack before recording commands.

#### Scenario: Incorrect profile
- **WHEN** a pack has the correct length but a different profile digest
- **THEN** the engine rejects the pack before reserving graph memory

### Requirement: Consecutive history
The engine SHALL run the real list alone on startup and after a discontinuity.

#### Scenario: New session
- **WHEN** a new session supplies its first ready 4K SDR image
- **THEN** the graph records no synthetic output

#### Scenario: Two consecutive images
- **WHEN** a consecutive pair is ready for X2
- **THEN** the graph records one real list and a single added list at phase 0.5

### Requirement: Confirmed presentation
The renderer SHALL count only confirmed flips and retain all in-use surfaces until replacement or drain.

#### Scenario: X3 output
- **WHEN** two consecutive eligible inputs are ready for X3 and both deadlines are met
- **THEN** the graph runs analysis once and synthesis at one third and two thirds in order
- **AND** both generated images precede the newer real image

#### Scenario: Partial X3
- **WHEN** the first added flip succeeds but the second misses its deadline
- **THEN** the renderer presents the real image, counts one added image and reports a partial interval

#### Scenario: Uncertain completion
- **WHEN** GPU completion or display replacement is uncertain and the owner cannot drain
- **THEN** the renderer blocks reuse until a successful close drains the queue
