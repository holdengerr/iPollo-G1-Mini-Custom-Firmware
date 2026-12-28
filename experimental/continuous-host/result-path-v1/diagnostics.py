"""Supplementary observations after a successful independent trial audit."""
def supplemental(report, folder, session, private, frames, credit, ledger,
                 age_reader, span_reader, result_reader):
    if report["session"] != session:
        raise ValueError("trial session mismatch")
    status = {}
    observations = {}

    def collect(name, filename, limit, reader, *args):
        try:
            data = private(folder / filename, limit)
            value = reader(data, session, *args)
        except FileNotFoundError:
            status[name] = "missing"
        except OSError:
            status[name] = "unreadable"
        except ValueError:
            status[name] = "invalid"
        else:
            observations[name] = value
            status[name] = "reconciled"

    collect("launch_age", "launch-age.v1", 32768, age_reader, frames, report)
    if "launch_age" in observations:
        collect("launch_spans", "frame-span.v1", 4096, span_reader, report,
                observations["launch_age"])
    else:
        status["launch_spans"] = "missing_dependency"
    if report["host_rx"]["result_frames"]:
        collect("result_paths", "result-path.v1", 40960, result_reader, report, credit, ledger)
    else:
        status["result_paths"] = "no_result_frames"
    return dict(status=status, observations=observations, sealed=False)
