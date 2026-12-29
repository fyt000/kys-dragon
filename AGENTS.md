# KYS Dragon

## Local development

- Use the assigned checkout. Base independent work on local `main`. Do not pull, push, or open a PR unless explicitly asked.
- Keep a linear history on local `main`: rebase or cherry-pick onto `main` and fast-forward merge when ready.
- Before editing, run `git status -sb` and `git remote -v` to confirm the checkout is `kys-dragon`. Leave other worktrees and unrelated changes alone.
- Use PowerShell 7. Keep builds, test saves, and temporary output in this checkout. Use distinct ports for concurrent servers.

## Game data and artwork

- The main checkout's `work/game` is the authoritative local copy (`D:\projects\kys-dragon\work\game` on this machine). Each worktree uses an independent snapshot. Git ignores these files, so merges do not transfer changes and removing a worktree can discard them.
- For code changes, use the worktree's copy. To test newer artwork, point `--hd`, `--portraits`, or `--biomes` at the corresponding pack in the main checkout and keep `--mod work/game` local.
- Make permanent asset changes only for an assigned asset task, in the main checkout, with one editor at a time. Preserve originals and player saves. If a worktree contains an asset change worth keeping, report its path before cleanup.

## Verification

- Before building or running, check for `mlcc/filefunc.cpp`, `work/game/kysmod.ini`, and the packs needed for the task. See [local setup](README.md#run-locally) if anything is missing.
- Verify the affected behavior and report what you tested. For native code, run `./build.ps1` and `ctest --test-dir build/Release --output-on-failure`.
