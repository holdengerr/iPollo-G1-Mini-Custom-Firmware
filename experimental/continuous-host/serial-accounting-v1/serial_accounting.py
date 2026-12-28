"""Validate decoded numeric receipt rows after independent integrity checks."""

import re


class Numeric:
    @staticmethod
    def need(ok):
        if not ok:
            raise ValueError("inconsistent serial accounting")

    @staticmethod
    def fields(line, name, n):
        label, *words = line.split(" ")
        Numeric.need(label == name and len(words) == n)
        Numeric.need(all(re.fullmatch(r"0|[1-9][0-9]{0,19}", w) for w in words))
        values = list(map(int, words))
        Numeric.need(all(v < 2**64 for v in values))
        return values


def check_rx(m, rows):
    # The predecessor receives all of its original rows in their original order.
    fields = m.fields(rows.pop(1), "host_rx", 16)
    startup, active, attempts, refused, rejected, delivered, used, failed = fields[:8]
    a4, status, start, repeat, result, trace, plain, tagged = fields[8:]
    _, _, issued, started, _, _, queries, _ = m.fields(rows[1], "service", 8)
    temps, _, _ = m.fields(rows[9 + queries], "temps", 3)
    m.need(
        a4 == 1
        and status == issued == start == started
        and plain
        and tagged == queries
        and plain + tagged == temps
    )
    # A read may straddle a frame boundary. Check the combined volume, not
    # a synthesized division into whole startup and reactor frames.
    size = (
        8 * (a4 + status)
        + 18 * (start + repeat)
        + 204 * result
        + 56 * trace
        + 24 * plain
        + 28 * tagged
    )
    m.need(
        startup >= 32 and active and startup + active == attempts == delivered == size
    )
    m.need(not (refused or rejected or used or failed))
    return dict(
        startup_bytes=startup,
        reactor_bytes=active,
        parser_attempts=attempts,
        unattempted_read_bytes=startup + active - attempts,
        attempted_undelivered_bytes=attempts - delivered,
        refused_bytes=refused,
        callback_rejections=rejected,
        delivered_bytes=delivered,
        terminal_used=used,
        receiver_failed=failed,
        a4=a4,
        status=status,
        started=start,
        repeated_start=repeat,
        result_frames=result,
        trace_pages=trace,
        plain_temperatures=plain,
        tagged_temperatures=tagged,
    )


def check(m, rows):
    tx = m.fields(rows.pop(2), "host_tx", 13)
    (
        jobs,
        acks,
        queries,
        drained,
        total,
        empty,
        pending,
        last,
        done,
        pressure,
        repeated,
        deferred,
        queued,
    ) = tx
    begin, end, *_ = m.fields(rows[2], "service", 8)
    rx = check_rx(m, rows)
    m.need(
        total == jobs + acks + queries == empty
        and pending == 0
        and 0 < begin <= last <= done < end
    )
    m.need(jobs == rx["started"] and queries == drained == rx["tagged_temperatures"])
    m.need(queued == 0 and acks + repeated + deferred == rx["result_frames"])
    rx["reactor_tx"] = dict(
        jobs=jobs,
        ack_writes=acks,
        queries=queries,
        full_writes=total,
        driver_empty_receipts=empty,
        last_write_ms=last,
        last_empty_ms=done,
        serial_pressure=pressure,
        pending_repeats=repeated,
        queue_deferrals=deferred,
        queued_at_close=queued,
    )
    return rx


def serial_accounting(lines):
    rows = list(lines)
    try:
        Numeric.need(rows[0].startswith("G1L1 "))
        Numeric.need(sum(x.startswith("host_rx ") for x in rows) == 1)
        Numeric.need(sum(x.startswith("host_tx ") for x in rows) == 1)
        return check(Numeric, rows)
    except (AttributeError, IndexError, TypeError) as exc:
        raise ValueError("invalid serial receipt") from exc
