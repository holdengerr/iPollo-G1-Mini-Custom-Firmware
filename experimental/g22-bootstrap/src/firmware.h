#ifndef G1_CONSOLIDATED_FIRMWARE_H
#define G1_CONSOLIDATED_FIRMWARE_H

#include "mcu_layout.h"

struct g1_clock_guards {
    uint32_t up_inclusive;
    uint32_t down_inclusive;
};

struct g1_startup_scratch {
    uint32_t board_byte;
    uint32_t regulator_payload;
    uint32_t regulator_readback;
    uint32_t calibration_byte;
};

struct g1_foreground_scratch {
    uint32_t diagnostic_reply;
    uint32_t mailbox;
    uint32_t rail;
    uint32_t regulator_payload;
    uint32_t regulator_readback;
};

extern const struct g1_clock_guards g1_stock_guards;
extern const struct g1_clock_guards g1_2100_guards;

void g1_init_uart_and_runtime(void);
uint32_t g1_crc32_loaded_words(uint32_t address, uint32_t word_count);
void g1_publish_startup_checksums(void);
_Noreturn void g1_mini_loader_main(void);
void g1_mini_app_startup(bool tuned, const struct g1_startup_scratch *scratch);
void g1_application_iteration(bool tuned, const struct g1_foreground_scratch *scratch);
_Noreturn void g1_mini_app_main(bool tuned, const struct g1_startup_scratch *startup,
                               const struct g1_foreground_scratch *foreground);
void g22_fullsize_republish_boot_state(void);

void g1_debug_text(uint32_t string_address);
void g1_debug_u32(uint32_t format_address, uint32_t value);

void g1_timer_init(void);
void g1_uart_rx_enable(void);
void g1_timer_irq(void);
void g1_uart_irq(void);
void g1_timer0_mining_countdowns(void);
void g1_timer2_governor_countdowns(void);
void g1_timer3_foreground(void);
void g1_spin_delay(uint32_t count);
void g1_wait_timer0_ticks(uint16_t count);
uint32_t g1_timer0_ticks(void);

uint8_t g1_selector_write(uint32_t selector, uint32_t word);
uint8_t g1_selector_read(uint32_t selector, uint32_t result_address);
void g1_diagnostic_dispatch(uint32_t reply);
void g1_diagnostic_request_step(uint32_t reply);
uint8_t g1_regulator_read(uint8_t address, uint8_t command, uint32_t data, uint8_t count);
void g1_regulator_delay35(void);
void g1_regulator_delay40(void);
void g1_regulator_delay45(void);
uint8_t g1_regulator_write(uint8_t address, uint8_t command, uint32_t data, uint8_t count);
uint8_t g1_regulator_read_retry(uint8_t address, uint8_t command, uint32_t data, uint8_t count);
uint8_t g1_regulator_write_retry(uint8_t address, uint8_t command, uint32_t data, uint8_t count);
void g1_regulator_startup(bool tuned, uint32_t board_byte, uint32_t payload, uint32_t readback);
void g1_program_regulators(bool tuned, uint32_t payload, uint32_t readback);
void g1_regulator_mailbox_step(bool tuned, uint32_t scratch);
void g1_periodic_regulator_step(bool tuned, uint32_t scratch, uint32_t rail_scratch,
                                uint32_t program_payload, uint32_t program_readback);

void g1_reset_asic_gates(void);
void g1_set_clock_control_words(void);
void g1_program_clock_scalars(void);
void g1_clock_adc_startup(uint32_t default_scalar, uint32_t scratch_address);
uint16_t g1_sample_sensor0_bcd(void);
uint16_t g1_sample_sensor1_bcd(void);
void g1_init_asic_banks(void);
void g1_configure_asic_mode(uint8_t mode);
void g1_store_asic_input_word(uint32_t destination, uint32_t source, bool reverse_bytes);
void g1_stage_asic_work_words(void);
void g1_read_asic_output_words(uint32_t source, uint32_t destination, uint8_t count,
                              bool reverse_words);

uint32_t g1_copy_mcu(uint32_t destination, uint32_t source, uint32_t byte_count);
uint16_t g1_crc16_mcu(uint32_t address, uint32_t length);
uint16_t g1_crc16_bytes(const uint8_t *bytes, uint32_t length);
void g1_uart_tx_mcu(uint32_t uart_base, uint32_t address, uint32_t length);
void g1_uart_tx_bytes(uint32_t uart_base, const uint8_t *bytes, uint32_t length);
void g1_init_result_ring_headers(void);
void g1_clear_result_queue(void);
void g1_primary_uart_timeout_step(void);
void g1_uart_receive_step(void);
void g1_handle_primary_command(uint8_t command, bool crc_valid);
void g1_uart_relay_receive_step(void);
void g1_job_load_current(void);
void g1_send_pending_work_relay(void);
void g1_queue_asic_completion(void);
void g1_accept_result_reply(uint8_t command, bool crc_valid);
void g1_service_result_tx(void);
void g1_tick_result_tx_retry(void);
void g1_progress_watchdog_step(void);
void g1_governor_step(const struct g1_clock_guards *guards);
void g1_foreground_job_step(const struct g1_clock_guards *guards, uint32_t diagnostic_reply);

#endif
