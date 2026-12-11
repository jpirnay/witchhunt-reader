# Development Workflow

This page defines the expected local workflow before opening a pull request.

## 1) Fork and create a focused branch

- Fork the repository to your own GitHub account
- Clone your fork locally and add the upstream repository if needed
- Enable repo hooks once per clone: `git config core.hooksPath .githooks && chmod +x .githooks/pre-commit`

- Branch from `master`
- Keep each PR focused on one fix or feature area

## 2) Implement with scope in mind

- Confirm your idea is in project scope: [SCOPE.md](../../SCOPE.md)
- Prefer incremental changes over broad refactors

## 3) Run local checks

```sh
./bin/clang-format-fix
pio check --fail-on-defect low --fail-on-defect medium --fail-on-defect high
pio run
```

CI (`.github/workflows/ci.yml`) enforces formatting (`clang-format`), plugin catalog consistency (`scripts/build_plugin_catalog.py --check`), static analysis (`pio check` / `cppcheck`), a build for all eight board environments (`default`, `x4pro`, `lilygo_t5s3`, `murphy`, `picco`, `x4c`, `sticky`, `eego_a4`), the host C++ tests (`ctest`) and Python unit tests (`test/tinyusb`, `test/lto`), `web-tests` (JS tests, web bundle identity and release-tag checks, and web flasher site check), and `sdk-pin` (`scripts/check_sdk_pin.sh`).
If your change touches code the host tests cover, run them locally too; see [Testing and Debugging](./testing-debugging.md#host-tests).
Use clang-format 21+ locally to match CI.
If `clang-format` is missing or too old locally, see [Getting Started](./getting-started.md).
If your change affects release automation, also dry-run the release workflows locally with `act` before opening the PR. See [Testing and Debugging](./testing-debugging.md#test-release-workflows-locally-with-act).

## 4) Open the PR

- Use a semantic title (example: `fix: avoid crash when opening malformed epub`)
- Fill out `.github/PULL_REQUEST_TEMPLATE.md`
- Describe the problem, approach, and any tradeoffs
- Include reproduction and verification steps for bug fixes

## 5) Review etiquette

- Be explicit and concise in responses
- Keep discussions technical and respectful
- Assume good intent and focus on code-level feedback

For community expectations, see [GOVERNANCE.md](../../GOVERNANCE.md).
