# G1 Mini Public Release Checklist

- Build image and record version, build date, and source commit or `nogit`.
- Generate release directory with image, compressed image, checksums, manifest, and operator docs.
- Validate clean boot, miner start, admin page load, and dashboard load.
- Validate that there is no default login. A build that still has `admin` / `admin` must not be released, and changing that password or the `root` password does not make it safe.
- Confirm that the image has no pool account, wallet or worker name, and that it does not mine until the owner enters one.
- Validate pool save, profile apply, and safe recovery.
- Validate telemetry settings save and restart behavior.
- Validate uploaded MCU firmware rejection for malformed manifest and acceptance for valid manifest.
- Validate support bundle download.
- Run at least one 8h default-profile test and one overnight default-profile test.
- Confirm no false fault LED on healthy runs.
- Confirm rail telemetry absence does not block miner startup.
- Record qualification results in `public-release/qualification-matrix.md`.
