from turns import timing

if not __debug__:
    raise SystemExit("Assertions required")

rows = [
    (1, 1, 20, 1, 1, 30, 2, 2, 2, 1, 50, 10, 1, 0),
    (2, 1, 40, 1, 1, 0, 0, 0, 0, 0, 70, 8, 0, 2),
    (3, 2, 90, 1, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0),
    (4, 2, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0),
]
g = timing(rows)
assert g[1]["first_to_retire"]["median"] == 20
assert g[1]["retired_after_retry"] == 1
assert g[1]["extract_to_unsent_clear"]["maximum"] == 30
assert g[2]["extract_to_first"]["observed"] == 0
assert g[2]["open_before_first"] == g[2]["no_extraction_event"] == 1
for bad in [rows + rows, [rows[0][:5] + (10,) + rows[0][6:]]]:
    try:
        timing(bad)
    except ValueError:
        continue
    raise AssertionError("invalid timing accepted")
print("Turn accounting checks passed")
