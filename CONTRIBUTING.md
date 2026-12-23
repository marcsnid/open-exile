# Contributing to Open Exile

## Issues and pull requests

File issues and pull requests for Open Exile on
[GitHub](https://github.com/marcsnid/open-exile). For bugs and feature requests
in upstream Open BoE (OBoE), use the
[OpenBoE issue tracker](https://codeberg.org/OpenBoE/oboe).

When filing an issue, include your platform and a concise description of the
expected and observed behavior. Include any error message or crash report. For a
feature request, describe the desired behavior and include any useful context.

## Contributing code

Fork the repository on GitHub, implement your changes, and open a pull request.
See [StyleGuide.md](StyleGuide.md) for coding conventions and
[README.md](README.md) for build and test commands.

When submitting a pull request:

- Do not commit binaries, junk files, or code that does not compile.
- Update documentation for behavior changes, including relevant Doxygen
  comments. Update the game or editor documentation in `doc/` when a change
  affects a player-visible or designer-visible interface.
- Follow the formatting rules in `StyleGuide.md`. Do not mix formatting-only
  changes with functional changes. Put necessary formatting cleanup in a
  separate commit, and avoid unrelated renames or reindentation.
- Build and launch the game, character editor, and scenario editor. Check basic
  actions such as starting or loading a game and creating or opening a scenario
  for editing.
- Build and run the unit tests. Update tests when an intentional behavior change
  requires it.
- Add unit test coverage for file I/O changes and for changes in areas that
  already have tests.
- If a game mechanics change could alter the behavior of old scenarios, preserve
  their original behavior and add tests for that behavior.
  `univ.scenario.is_legacy` identifies an old scenario.
