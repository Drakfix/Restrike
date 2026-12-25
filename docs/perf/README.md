# Notes from the earlier version

These notes, `BENCH_ROUTE.md` and `tools/` come from our earlier version (branches `main` and `perf/*`), which was based
directly on the original port. This branch is based on dombom645's inFAMOUSreborn Tuned instead.

- **[TUNED_BASE.md](TUNED_BASE.md)** is current: why the base changed, what is moved over and in which order.
- The other files describe the earlier renderer and job system. The measurements and dead ends are still useful, the
  switches they name often do not exist here.
- `tools/bench_run.py` takes the launcher's switches from `installer/infamous.toml` and uses its own settings file, so
  the player's settings are neither read nor changed.
- **[OPTIMIZATION_LOG.md](https://github.com/Drakfix/inFAMOUS-Reborn-Enhanced/blob/main/OPTIMIZATION_LOG.md)** (branch `main`) is the full history.
