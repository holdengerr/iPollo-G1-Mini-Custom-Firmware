"""Decode a worker fault observation. Never admits work or indicates safe retry."""
import re


def parse(data, session):
    if not isinstance(data, bytes) or len(data) >= 128 or not re.fullmatch(
            rb'G1SP1(?: (?:0|[1-9][0-9]{0,9})){8}\n', data):
        raise ValueError('bad start-prefix record')
    sid, stopped, job, cutoff, previous, used, kind, failed = map(int, data.split()[1:])
    if not (0 < sid == session < 2**32 and 0 < cutoff <= job < 2**32 and
            previous+1 == job and stopped <= 1 and failed <= 1 and
            ((kind == 0 and used == 0) or (kind == 1 and 1 <= used <= 2) or
             (kind == 2 and 3 <= used <= 17) or (kind == 3 and 1 <= used <= 204))):
        raise ValueError('inconsistent start-prefix record')
    return dict(session=sid, stopped_flag=bool(stopped), pending_job=job, cutoff=cutoff,
                previous_started=previous, retained_bytes=used, receiver_failed=bool(failed),
                observation=('empty','common_header','started_prefix','other')[kind])
