# Development checks

## Purpose

Give contributors and CI a shared way to check a change before building the payload.

## Requirements

### Requirement: Portable host checks

The repository SHALL provide a single command that validates OpenSpec and runs the C host tests without a PS5 SDK.

#### Scenario: Clean checkout

- **GIVEN** a Linux checkout with Clang, sanitizer runtimes and Node.js dependencies installed
- **WHEN** a contributor runs `npm run check`
- **THEN** strict OpenSpec validation and the resolution, LFC, FG and hardening suites run
- **AND** temporary test executables are removed on exit

#### Scenario: Failed check in CI

- **WHEN** validation, compilation or a host test fails
- **THEN** the command exits with a nonzero status
- **AND** CI skips the ELF build
