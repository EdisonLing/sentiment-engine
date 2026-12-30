# Contributing to sentiment-engine
to build and test see [BUILDING.md](BUILDING.md) and [TESTING.md](TESTING.md)

## Commit messages and pull request titles
both follow [Conventional Commits](https://www.conventionalcommits.org/en/v1.0.0/): `type(area): what the change does`. pull requests are normally squash merged, so the title becomes the commit message on `main`

- **type**: `feat`, `fix`, `refactor`, `perf`, `test`, `docs`, `build`, `ci` or `chore`
- **area**: the part it changes, such as `overlay` or `protocol`. leave it out if there's no clear one
- **what it does**: written like a command ("add", not "added"), short, accurate and without a full stop
- put a `!` before the colon if it breaks something older, such as clients or settings files

examples:
- `feat(launcher): add an item that opens the clips folder`
- `fix: stop the replay buffer at once when the encoder is behind`
- `feat(protocol)!: rename a field of engine.status`

the format is only for the first line of a commit message and the title of a pull request. the description below it is plain text, and has a "To test before merging" checklist when there's something to try by hand
