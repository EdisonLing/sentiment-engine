# sentiment-engine docs
building and testing live at the repo root ([BUILDING.md](../BUILDING.md), [TESTING.md](../TESTING.md)), and so do the rules for commit messages and pull requests ([CONTRIBUTING.md](../CONTRIBUTING.md))

### Using the engine
- [launcher.md](launcher.md): `sentiment-launcher`, which runs the engine and overlay from the notification area
- [configuration.md](configuration.md): the config file and every setting in it
- [overlay.md](overlay.md): the on-screen indicator, `sentiment-overlay`
- [protocol.md](protocol.md): finding, connecting to and commanding a running engine

### Engine internals
how the shipped engine works, in `architecture/`. the [README](../README.md) architecture section is the overview
- [architecture/obs-engine.md](architecture/obs-engine.md): the libobs engine: its pieces, threads and rules

### Developing the engine
dev-only tooling and process, nothing that ships, in `development/`
- [development/testing.md](development/testing.md): how the test suite is built and why
- [development/ci.md](development/ci.md): what GitHub Actions runs on every push and for a release
- [development/packaging.md](development/packaging.md): making the release zip, its licenses and source archive, and the check that guards them
- [development/performance.md](development/performance.md): what has been measured and tuned, and how to measure again
