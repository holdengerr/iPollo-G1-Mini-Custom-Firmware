# Archived accepted-work scorer

`score_archives.py` reads the pinned hour-audit and ten-minute metrics schemas and checks accepted-response counts and credited difficulty against their receipt ledgers. It also reads stock scheduler CSV measurement phases as **counter-only** evidence. A stock accepted counter has no per-share difficulty ledger, so the scorer returns `null` for accepted difficulty and refuses a difficulty-weighted stock/custom comparison.

Run `python score_archives.py AUDIT.json [METRICS.json|STOCK.csv ...]`. Its stationary Poisson intervals describe count variability only, under the assumptions stated in each output. They are not treatment-effect or hashrate intervals. No wall-power measurement is inferred.

`python -B test_score_archives.py` checks the local saved hour, two ten-minute custom runs and two stock CSVs when those external archives are available. Set `G1_RESEARCH_WORKSPACE` to the root containing `outputs/` if it is not the parent of this source repository. The source checkout contains no raw pool transcript or production configuration.
