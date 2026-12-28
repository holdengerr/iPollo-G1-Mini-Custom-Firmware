static bool acknowledge_a4(void)
{
    const uint32_t first = 0x000355ffu;
    const uint32_t last = 0x08bfa4a4u;
    uint32_t remaining = SOURCE_A4_POLL_LIMIT;
    for (unsigned i = 0; i < 8; ++i) {
        for (;;) {
#ifndef SOURCE_A4_HOSTED
            __asm__ volatile("fence iorw,iorw" ::: "memory");
#endif
            uint32_t status=mcu_read32(STATUS);
            if (status & RX_READY) return false;
            if (status & TX_READY) break;
            source_service_core_mailbox();
            if (--remaining == 0) return false;
        }
#ifndef SOURCE_A4_HOSTED
        __asm__ volatile("fence iorw,iorw" ::: "memory");
#endif
        uint32_t word = i < 4 ? first : last;
        mcu_write32(G1_UART_HOST, (uint8_t)(word >> (8u * (i & 3u))));
    }
    return true;
}
