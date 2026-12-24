# The kernel of the tabernetes pods

This directory and the commits on top of a stable release are the changes of
[tabernetes](https://github.com/jkroepke/tabernetes) to Linux. This fork
exists to build its pod kernel; nothing here goes upstream.

## Branches and releases

- `tabernetes/<series>-<arch>`, for example `tabernetes/7.4-x86`: the stable
  releases of one series with our commits. `x86` is the i386 kernel that runs
  in [v86](https://github.com/jkroepke/v86), `wasm` the port to WebAssembly.
- `v<version>-tabernetes-<arch>.<n>`, for example `v7.4.1-tabernetes-x86.1`:
  a released kernel. `n` counts the builds with our changes to one stable
  release. tabernetes pins such a release by its checksum.

**Never delete or move a tag.** It is the source of a kernel that
tabernetes has shipped, and the GPL asks for it.

## What happens on its own

`.github/workflows/tabernetes.yaml` builds every push to a branch and
releases it when the kernel changed. Once a day it also merges the newest
stable release of the series (`merge-stable.sh`), builds it, and only then
pushes the merge and releases. GitHub runs the daily job on the default
branch only, so the newest series is the default branch.

The job fails when a stable release conflicts with our commits, or when the
function order is stale. Merge by hand then:

```bash
git clone --depth 1 -b tabernetes/7.4-x86 https://github.com/jkroepke/linux
cd linux
tabernetes/merge-stable.sh     # lists the files that conflict
```

## Files

| File | What |
| --- | --- |
| `x86.config` | the options on top of `tinyconfig`, with the reasons |
| `kernel-order.txt`, `kernel-order.md` | the order of the hot functions, why and how to renew it |
| `Dockerfile` | builds `vmlinux` |
| `merge-stable.sh` | merges the newest stable release of the series |

## Build it

```bash
docker build -f tabernetes/Dockerfile --output type=local,dest=out .
```

To try the result in a checkout of tabernetes, before a release:

```bash
docker build --build-context kernel=<this tree>/out/kernel --output type=local,dest=dist/vm vm
```

## A new series

1. `git switch -c tabernetes/7.5-x86 v7.5` and cherry-pick our commits,
   in a clone with history:
   `git cherry-pick --first-parent --no-merges v7.4..tabernetes/7.4-x86`.
2. Check the function order (`kernel-order.md`) and renew it if needed.
3. Push the branch, wait for its release, and update tabernetes.
4. Make it the default branch once tabernetes runs it.
