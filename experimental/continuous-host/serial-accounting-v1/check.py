from serial_accounting import serial_accounting

if not __debug__:
    raise SystemExit("Assertions required")

base = (
    [
        "G1L1 ",
        "host_rx 32 748 780 0 0 780 0 0 1 2 2 0 3 1 1 1",
        "service 90 110 2 2 1 0 1 8",
    ]
    + [""] * 8
    + ["temps 2 2 2"]
)


def test(v):
    rows = base.copy()
    rows.insert(2, "host_tx " + " ".join(map(str, v)))
    parsed = serial_accounting(rows)
    assert len(rows) == len(base) + 1
    return parsed["reactor_tx"]


v = [2, 3, 1, 1, 6, 6, 0, 100, 101, 1, 0, 0, 0]
assert test(v)["ack_writes"] == 3
assert test([2, 1, 1, 1, 4, 4, 0, 100, 101, 1, 1, 1, 0])["ack_writes"] == 1
for x in (
    [2, 4, 1, 1, 7, 7] + v[6:],
    v[:7] + [89, 101] + v[9:],
    v[:7] + [100, 110] + v[9:],
):
    try:
        test(x)
    except ValueError:
        continue
    raise AssertionError(x)
for i in [*range(9), 10, 11, 12]:
    x = v.copy()
    x[i] += 2 if i != 8 else -2
    try:
        test(x)
    except ValueError:
        continue
    raise AssertionError(i)
for invalid in ([], base, base + ["host_tx 0"], base + [base[1]]):
    try:
        serial_accounting(invalid)
    except ValueError:
        continue
    raise AssertionError("invalid rows accepted")
print("Host serial accounting checks passed")
