/* Timer0 has just been initialized. Count changes, not elapsed time.
 * The poll cap matches the existing boot wait and is not a timeout in ms. */
static __attribute__((noinline)) bool timer_progress(uint32_t polls)
{
    uint32_t last = mcu_read32(0x3de4u);
    unsigned changes = 0;
    while (polls) {
        --polls;
        uint32_t now = mcu_read32(0x3de4u);
        if (now == last) continue;
        if (now - last != 1u) return false;
        last = now;
        if (++changes == 2) return true;
    }
    return false;
}
