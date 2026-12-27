# continuous integration
what GitHub Actions runs and how a runner gets libobs. for running the same things on your PC see [TESTING.md](../../TESTING.md)

## every push
`.github/workflows/ci.yml` runs on every pushed branch, and on pull requests from forks:

| Job | What it does | Fails when |
|---|---|---|
| `libobs` | builds libobs and vcpkg's packages if the cache doesn't have them | the script or a download fails |
| `test` | Debug build, `ctest --preset debug -LE live` | a test fails |
| `memory checks` | the same tests in an AddressSanitizer build (`asan` preset) | a test fails or touches memory it shouldn't |
| `code analysis` | builds the engine with MSVC's `/analyze` and clang-tidy (`analyze` preset) | either finds something |
| `package` | `scripts\make-package.ps1`, which checks the zip | the zip fails its check |

tests labeled `live` need a GPU, a display and capture devices, which the runners don't have: they are left out, so run the whole suite on a PC before a release. the zips of the `package` job can be downloaded from the run's page for 7 days

a newer push to the same branch cancels the run of the older one

## a version tag
`.github/workflows/release.yml` runs the jobs above for a tag like `v1.2.3`, makes the sources zip and puts all three zips on a draft release. see [packaging.md](packaging.md#to-release). only the job that makes the draft may write to the repository, and it runs no code from it

## what a runner needs
`.github/actions/setup-build` prepares each job: the environment of x64 Native Tools Command Prompt for VS, libobs, and vcpkg's packages
- libobs takes 30 to 60 minutes to build, so its install folder is cached. the cache's key is the content of `scripts/build-libobs.ps1`: a new OBS release, or any other change to that script, builds it again. GitHub drops a cache nobody used for 7 days, and then the next run builds it again too
- a branch can use the caches of `main` but not those of another branch, so `main` should have a finished run first
- it is built in `C:\dev\obs-studio`, the script's default folder
- the vcpkg cache is saved per runner image, since vcpkg rebuilds its packages when the compiler changes. the `libobs` job fills it before the other jobs start, so they don't each download and build the packages
- GitHub never replaces a saved cache: to drop a bad one, delete it on the repository's Actions > Caches page, or change its key

actions are pinned to a commit, with the version in a comment, so a moved tag can't change what runs. only GitHub's own actions are used
