# Exact publication allowlist

Publish only these ten text files under a new versioned `experimental/continuous-host/journal-prompt-observe-v1/` directory:

| File | Purpose |
| --- | --- |
| `.gitattributes` | Scope LF normalization to this source directory. |
| `README.md` | Behavior, reproduction and qualification limits. |
| `SOURCE_ALLOWLIST.md` | Exact source disclosure list. |
| `SOURCE_SHA256SUMS` | Hashes for the nine other files; excludes itself. |
| `custom_mcu_host_journal_prompt_v1.lua` | Versioned host policy and O call. |
| `epoch_segmented_observe.c` | Finite indexed chained journal with O record. |
| `sha256.c` | SHA-256 implementation used by journal. |
| `sha256.h` | SHA-256 interface. |
| `build.py` | Portable native/optional ARM source build. |
| `test_observation.py` | Focused native/optional ARM O-record tests. |

Exclude compiled host/ARM executables, ELF/map/disassembly files, raw CMD00/CMD04 frames, pool credentials, target logs, controller scripts, private runbooks, local replay receipts, temporary journals and source-tree paths outside this allowlist. The source-only package is not a hardware dispatch.
