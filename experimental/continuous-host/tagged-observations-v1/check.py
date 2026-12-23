import sys
from audit import bounds

if not __debug__:
    sys.exit("enable assertions")
lines = [line.split() for line in sys.stdin]
assert lines and all(row[0]=="Q" for row in lines)
rows = [tuple(map(int, row[1:])) for row in lines]


def reduce_case(data):
    return bounds(data, count=2, peak=20, before_work=997, quiet=1410, stop_reply=1416)


result = reduce_case(rows)
assert result == dict(matched=2, age_upper_ms=[20, 2],
                      preparse_stamp_to_check_upper_ms=[6, 1],
                      before_work_to_first_check_upper_ms=23,
                      between_requests_upper_ms=[404],
                      last_request_to_stop_reply_upper_ms=15)
for invalid in (rows[1:], rows[::-1], [rows[0],rows[0]],
                [rows[0], (2, 10, 8192, 1402, 1403, 1403)],
                [rows[0], (2, 7, 12437, 1402, 1403, 1403)],
                [rows[0], (2, 10, 12437, 1402, 1403, 1402)],
                [rows[0], (2, 10, 12437, 1383, 1403, 1403)]):
    try:
        reduce_case(invalid)
    except ValueError:
        continue
    raise AssertionError("accepted malformed observation")
print("tagged receipt checks passed")
