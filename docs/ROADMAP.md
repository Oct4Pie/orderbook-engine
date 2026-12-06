# Roadmap

- Measure Linux handoff latency on known physical cores and collect branch and cache counters. Affinity worked in a local Colima VM. Bare-metal topology and counters remain open.
- Replay more sessions and vary latency and fees before tuning the strategy.
- Add live session sequencing and gap recovery. The CLI currently replays local ITCH files. A CME MDP 3.0 adapter is optional.
- Verify the GitHub Actions workflow on hosted runners. From a checkout whose branch is already on GitHub, run `gh workflow run ci.yml --ref BRANCH` and `gh run watch RUN_ID`. The local suite and workflow lint have passed.
