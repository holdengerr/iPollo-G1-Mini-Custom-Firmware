# Contributing

## Where things go

| Change | Place |
|---|---|
| Web pages | `src/web/` |
| Web endpoints, helpers, services | `src/openwrt/cgi/`, `bin/`, `init/` |
| Mining program and its helpers | `src/miner/` |
| Power, standby, guard | `src/standby/` |
| Not proven on a miner, or not part of the image | `experimental/NAME/`, with a README that states its status |
| Facts about the hardware | The [research repository](https://github.com/holdengerr/iPollo-G1-Mini-Research) |

Never add vendor firmware, extracted root filesystems, raw recordings, built images, logins, pool names or addresses from your own network. [What is not published, and why](docs/components.md#not-published)

## Pull requests

1. **Look first.** Read [Components](docs/components.md) and the open pull requests. Extend the current implementation instead of adding another.
2. **One purpose.** Branch from `main`. If a change needs another open pull request, add to that one instead of stacking a new one.
3. **Test.** Run the checks below. Add new tests to `tools/ci/tests.txt`.
4. **Say what is proven.** Use these words in the description:
   - *Tested on a miner*, with the date, the run and its limits
   - *Tested offline*
   - *Not tested*
5. **If it needs a hardware test**, list the smallest test that would settle it. Keep the pull request open until that is done if the change affects cooling, voltage, start-up or stopping.
6. **Update the docs in the same change**: the status in `docs/components.md`, the user pages, and `CHANGELOG.md` if a user would notice.
7. **Merge with a merge commit**, so that original commits stay. Close a replaced pull request with a link to its replacement. Keep its branch.

Merging means that the source is accepted. It does not mean that the change is released or safe to install.

```sh
python3 tools/ci/check_repo.py .
python3 tools/ci/run_tests.py
tools/build.sh all /tmp/g1-build    # if you changed C code
```

[Build guide](docs/developer/building.md) · [Release process](docs/developer/release-process.md)
