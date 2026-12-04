"""Memory parameters for the local RV32I model used by the loader fixture."""

MASK = 0xffffffff
APP_START = 0x10000
DATA_START = 0x3000
STACK_START = 0x7000
STACK_TOP = 0x8000
LOADER_START = 0x1000


def expect(condition, message):
    if not condition:
        raise ValueError(message)
