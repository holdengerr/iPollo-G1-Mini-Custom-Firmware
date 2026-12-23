"""Offline link only. An unbound provider must reject before peripheral setup."""
def reject_unbound(boot,provider):
    b=boot.read_text()
    h="    init_primary_uart();"
    assert b.count(h)==1
    b=b.replace(h,'''    /* Pure capability check, before any peripheral setup. The foreground
     * must still establish fresh elapsed and witness readings. */
    extern bool tc_provider_available(void);
    if (!tc_provider_available()) return;
'''+h)
    boot.write_text(b)
    p=provider.read_text()
    assert "return false;" in p and "tc_provider_available" not in p
    provider.write_text(p+"\nbool tc_provider_available(void) { return false; }\n")
