# Changelog and releases

A release is an annotated `x.y.z` tag. Pushing it runs
`.github/workflows/release.yml`, which builds the AppImage, the Windows NSIS
installer, the macOS DMGs (x86_64 and arm64) and the Android APK (arm64-v8a),
and publishes them on the
GitHub release with the tag's message as its release notes. The app's
version (shown in the About dialog) comes from the same tag via
`git describe` (`fronts/desktop/cmake/Version.cmake`).

Branches follow git flow (`docs/development.md`, "Branches and git flow"):
`develop` collects the work, `master` holds only released versions, and a
release is prepared on a `release/<x.y.z>` branch (a `hotfix/<x.y.z>` one
for an urgent fix to the released version).

Every push to the `develop` branch runs `.github/workflows/develop.yml`: the same
builds (`build.yml`, shared with the release), kept for 14 days as the
run's artifacts (Actions → the run → Artifacts) instead of being published.
Their names carry `git describe`, e.g. `CloudMus-0.5.1-12-gabc1234-…`. They
have no usage statistics (so testing doesn't skew them) but do send crashes
to Sentry, and their symbols are uploaded there. A newer push cancels the
build of the one before it.

A pull request from a branch of this repository gets the same builds, from
`.github/workflows/pull-request.yml`, on every push to it. A pull request
from a fork is built too, but GitHub gives it no secrets: its builds send no
crash reports and no symbols are uploaded. The first one from a new
contributor waits for "Approve and run workflows" on the pull request's page;
look through what it changes (`.github/` and the build scripts above all)
before pressing it.

The release notes are also what the app's updater shows users: at startup
and from the About page's "Check for updates", it lists the notes of every
release newer than the running version (so keep them as `- ` bullets), and
downloads the release's AppImage, `-Setup.exe` or DMG asset — keep those
names (`CloudMus-<v>-x86_64.AppImage`, `CloudMus-<v>-x86_64-Setup.exe`,
`CloudMus-<v>-x86_64.dmg`, `CloudMus-<v>-arm64.dmg`). Drafts and
prereleases are never offered.

The check reads the list of releases from `releases.json` on GitHub Pages
(`https://cloudmus.github.io/cloudmus/releases.json`), published after each
release by `.github/workflows/pages.yml` together with the slides of What's New.
The release workflow also attaches the file to the release itself: versions up
to 0.8.0 read it there, and later ones do when Pages fails, so don't drop it.
Notes edited on GitHub after that reach the app once the Pages workflow is run
by hand (Actions → Pages → Run workflow, or `gh workflow run pages.yml`);
for the older versions, upload a new `releases.json` to the latest release
(`.github/releases-json.sh` makes it).

The DMGs are signed ad hoc, not with a Developer ID: the first start of a
downloaded copy needs System Settings → Privacy & Security → Open Anyway
(the release notes may say so). Updates installed by the app itself don't.

The APK (`CloudMus-<v>-arm64-v8a.apk`) updates itself from the GitHub release,
as the desktop builds do (`docs/android.md`, "Updates"). Every build, of a
release or not, is signed with the one key
from the secrets `CLOUDMUS_ANDROID_KEYSTORE_BASE64`, `CLOUDMUS_ANDROID_KEY_ALIAS`
and `CLOUDMUS_ANDROID_KEYSTORE_PASSWORD`, and fails without them: Android won't
update an app from an APK signed with another key, so losing this one means
everyone reinstalls and signs in again — and the app's own updates stop
working. Keep a copy of it outside GitHub.
The APK has no crash reports or usage statistics yet.

## Changelog

`CHANGELOG.md` is seeded from git by `./update-changelog-from-git.sh`: it
inserts a `# X.X.X (<date>)` heading on top with one `- ` bullet per commit
subject since the last version in the file. `X.X.X` is replaced with the
real version when releasing.

### Tidying up the changelog

Edit only the section for commits since the last tagged release
(`git tag -l`) — typically the topmost, still-unreleased `# X.X.X` heading.
For each entry in that section:

- Drop entries of no interest to CloudMus users (people using the player)
  or backend/front authors (people relying on the protocol): routine
  `README`/`AGENTS.md` touch-ups, internal test/CI/build-tooling churn,
  typo fixes, reverted or rolled-back intermediate steps, and other commits
  that don't change user-visible behavior, a supported service's features,
  or the protocol.
- Refactors and source-tree reorganizations (moving files, renaming
  classes, replacing QSS with a custom `QStyle`, splitting modules) are not
  interesting on their own — drop them, unless they visibly change the
  app's look or behavior; then describe that change instead.
- Rephrase entries that describe an implementation step (a class name like
  `ThemedSlider`/`HeroPanel`, a file path, a `cloudmus-qt:` prefix) into a
  plain description of the resulting user-visible capability.
- Consolidate a run of incremental commits that build up one feature (e.g.
  several commits landing Yandex "My Wave") into a single bullet describing
  the feature's end state.
- Multiple commits touching the same component (the tray, notifications,
  menus, a specific backend such as Yandex Music) collapse into one bullet
  naming that component once.
- Protocol changes stay, briefly, with the protocol version they bring
  (e.g. "Protocol 1.3: playlist editing, `feedback.unlike`/`undislike`") —
  details belong in `docs/protocol-changelog.md`.
- Keep bug fixes, new features, new backends/services, new
  packaging/install/release options (e.g. the AppImage) — these are what
  users read the changelog for. Still aim to leave only what matters most:
  fold minor entries (small visual polish) into a closely related bullet.

Preserve the formatting: one heading per release (`# <x.y.z> (<date>)`,
`# X.X.X (<date>)` while unreleased), one `- ` bullet per entry, in English.
Do not touch already-released sections.

Order entries in three groups: new features, then changes to existing
behavior (including docs/process changes), then bug fixes. Within a group,
keep the original newest-first order.

## Making a release

1. Start from an up-to-date `develop` with fresh tags:
   `git checkout develop && git pull && git fetch --tags --force origin`
   (a tag may have been moved or created on GitHub).
2. Run `./update-changelog-from-git.sh`.
3. Tidy up the new section (see above).
4. Pick the version: only bug fixes → patch (`0.1.0` → `0.1.1`); anything
   new → minor (`0.1.0` → `0.2.0`). Replace `X.X.X` in the heading with it.
   **Stop here**: show the user the tidied section with the version and wait
   for their approval — they may reword, drop or merge entries. Don't commit,
   tag or push before that.
5. Move the uncommitted changelog to the release branch and commit it as
   `Release <x.y.z>`:

   ```bash
   git checkout -b release/<x.y.z>     # what `git flow release start` does; it refuses a dirty tree
   git commit -am "Release <x.y.z>"
   ```

6. If this release has highlight slides (`highlights/<x.y.z>/`), check that
   the folder is named after the version picked and that each slide's feature is
   in the release. They are published from `develop` on their own
   (`docs/highlights.md`, "Publishing"); look that the last Pages run passed. A
   release without slides is fine — the dialogs then show the notes alone.

7. Create an annotated tag on that commit whose message is the version
   followed by that release's changelog bullets, merge the branch into
   `master` and `develop`, and push all three:

   ```bash
   git tag -a <x.y.z> -F <message-file>
   git flow release finish -n <x.y.z>  # -n: the tag is already there
   git push origin master develop <x.y.z>
   ```

   Without the `git flow` tool: `git checkout master && git merge --no-ff
   release/<x.y.z>`, the same into `develop`, then
   `git branch -d release/<x.y.z>`.

The tag goes on the `Release` commit, not on the merge into `master`: that
commit is in both branches, so `git describe` on `develop` counts from the
new version too.

## Making a hotfix

An urgent fix to the released version, without what's on `develop`:

1. `git fetch --tags --force origin`, `git checkout master && git pull`,
   `git flow hotfix start <x.y.z>` with the next patch version.
2. Commit the fix(es) on `hotfix/<x.y.z>`.
3. Changelog and approval as in "Making a release", steps 2–4 (the version
   is the branch's), then `git commit -am "Release <x.y.z>"` on the hotfix
   branch.
4. Tag, finish and push:

   ```bash
   git tag -a <x.y.z> -F <message-file>
   git flow hotfix finish -n <x.y.z>
   git push origin master develop <x.y.z>
   ```

   If `develop` has moved on, the merge into it may conflict: resolve it,
   the fix must reach the next release too.
