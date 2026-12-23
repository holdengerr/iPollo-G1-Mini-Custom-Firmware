"""Offline timing reduction for one already authenticated, complete trial."""


def bounds(rows, *, count, peak, before_work, quiet, stop_reply):
    """Consume decoded Q records. All timestamps are monotonic ms on one boot."""
    if not (1 <= count == len(rows) <= 192 and
            0 < before_work <= quiet <= stop_reply < 2**64):
        raise ValueError("incomplete window")
    previous = before_work
    sequence = previous_turn = 0
    ages, gaps, after_stamp = [], [], []
    for index, row in enumerate(rows, 1):
        tag, seq, turn, request, preparse, checked = row
        if (tag != index or not sequence < seq < 2**32 or
                not previous_turn < turn < 2**30 or
                not previous <= request <= preparse <= checked <= quiet):
            raise ValueError("discontinuous query")
        # The preparse stamp comes before final byte validation.
        # Only checked lies after parsing. Add one for floor rounding.
        ages.append(checked - request + 1)
        if ages[-1] > 20:
            raise ValueError("late observation")
        after_stamp.append(checked - preparse + 1)
        if index > 1:
            # MCU request processing lies somewhere in each bracket.
            gaps.append(checked - rows[index-2][3] + 1)
        previous, sequence, previous_turn = checked, seq, turn
    if max(ages) != peak:
        raise ValueError("peak mismatch")
    return dict(matched=count, age_upper_ms=ages,
                preparse_stamp_to_check_upper_ms=after_stamp,
                before_work_to_first_check_upper_ms=rows[0][5]-before_work+1,
                between_requests_upper_ms=gaps,
                last_request_to_stop_reply_upper_ms=stop_reply-rows[-1][3]+1)
