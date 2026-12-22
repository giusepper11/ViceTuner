# Working on ViceTuner

## Start here

- Read the relevant section of README.md and SETTINGS.md before changing user-facing behavior.
- Inspect `git status --short` and preserve unrelated work.
- With Node.js 24 and npm, run `npm ci` from the repository root. Use `npx openspec` for the pinned CLI. For skills that invoke it directly, prepend the local binary directory with `export PATH="$PWD/node_modules/.bin:$PATH"`.

## Plan behavior changes

Run `npx openspec list` and check `openspec/specs/` for existing requirements. Continue a matching change when one exists. For new behavior, use the Codex skill `$openspec-propose` or run `npx openspec new change <kebab-case-name>` and follow `npx openspec status --change <name>`. Keep proposals, scenarios and tasks in `openspec/changes/<name>/`. Update tasks as work is verified. Archive completed changes with `npx openspec archive <name>` after review.

## Edit and verify

- C tests live in `src/tests/`. Register new host suites in `scripts/test-host.sh` so local checks and CI stay aligned.
- For settings changes, check the configuration code in `src/vt/`, the controls in `ui/index.html` and SETTINGS.md together. Edit source files and let the build regenerate embedded headers.
- Run `npm run check` before handoff. To isolate failures use `npm run check:spec` or `npm run test:host`. The host tests use Bash and Clang with ASan and UBSan. Set `CC=clang-18` to match CI.
- For UI changes run `npm run test:ui` with Chromium as described in README.md.
- For payload changes follow the build instructions in README.md. Report host results, ELF build status and any remaining console checks separately.
