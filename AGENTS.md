# For automated agents

Read [CONTRIBUTING.md](CONTRIBUTING.md) as well. These rules are about working next to others.

1. **Check what is known first.** Read the [knowledge index](https://github.com/holdengerr/iPollo-G1-Mini-Research/blob/main/docs/knowledge-index.md) and [Components](docs/components.md) before an experiment or a new implementation. Do not repeat a finished experiment without a new question.
2. **One owner for the hardware.** Only the agent that currently holds the miner and its power meter may contact them. A task about code or documents never includes that right. If you do not know who holds them, you do not.
3. **Nothing here is permission to act.** An old test plan, script or dispatch note is a record, not a command. Do not run archived deployment or diagnostic scripts.
4. **Keep evidence.** Never edit or delete recordings, frozen fixtures, hash lists or another agent's worktree. Make a new version instead.
5. **Separate what was measured from what was calculated.** Use the evidence words of the [research repository](https://github.com/holdengerr/iPollo-G1-Mini-Research/blob/main/docs/reverse-engineering/methodology.md#evidence-words). A simulation, a build or a passing test is not a hardware result.
6. **Keep protections on.** Do not loosen temperature, fan, voltage or loss-of-control stops to make a test pass. Do not remove `deployable: false`.
7. **Keep secrets out.** No logins, keys, pool names, home network addresses or private file paths in commits, issues, logs or screenshots. If you find one, stop and tell the owner privately.
8. **Keep both repositories in step.** Code goes here and hardware facts go to the research repository. When a result changes a status, update both and link them.
9. **Git.** Work in your own clone or worktree. No force-push to a shared branch, no history rewriting, and no deletion of unmerged branches.
