"""Apply once to a disposable credit-enabled direct host tree."""


def apply(root):
    if not __debug__:
        raise ValueError("assertions required")
    src = root / "src"
    changes = {}

    def edit(name, old, new):
        path = src / name
        text = path.read_text()
        assert text.count(old) == 1, name
        changes[path] = text.replace(old, new)

    hook = "    if (pool && r->credits && !cr_write("
    edit("reactor.c", hook, """    /* Linux nonblocking stream backpressure. No bytes accepted.
     * Keep the existing absolute deadline, discard the bound line and ID.
     * Never defer a zero return, partial write or ambiguous failure. */
    if (pool && sent == -1 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
        host(r)->pool.wait_request=ticket->receipt.request;
        return false;
    }
""" + hook)
    edit("pool.c", """No send was attempted. Retire this unused ID. Consider the
         * original ledger row afresh after the input has been parsed.""",
         """No bytes transferred. Retire this ID. Revalidate the
         * original ledger row on a later writable turn.""")
    edit("pool.h", """An input race before the first send can set wait_request to the
 * exact pending ID and return false. Discard all serialized bytes. Any
 * attempted write excludes this path, even if it reports zero bytes.""",
         """Only an input race before send or send returning -1 with
 * EAGAIN/EWOULDBLOCK may set wait_request to the exact pending ID
 * and return false. Discard all serialized bytes. Zero is terminal.""")
    for path, text in changes.items():
        path.write_text(text)
