# Release 1.2.1

This directory describes the public `1.2.1` build.

## Download

Use the GitHub Releases tab to download the ready-to-flash artifacts.

Public assets:

- `G1M-1.2.1.img`
- `G1M-1.2.1.img.gz`
- `checksums.txt`
- `manifest.json`

## Highlights

- restart-aware dashboard graphs that no longer plot startup gaps as zero performance
- standalone multi-bus MCU loading and post-load verification without cgminer
- transaction-locked MCU and rail telemetry with validated DDR register-pair reads
- bounded-backoff miner supervision and improved support diagnostics
- DHCP networking and a blank pool worker/account by default

Operators must configure their own pool identity before mining starts.
