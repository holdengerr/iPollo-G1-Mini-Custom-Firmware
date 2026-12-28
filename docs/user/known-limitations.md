# Known limitations

> [!CAUTION]
> **Security problem in 1.2.0, 1.2.1 and 1.2.2-beta.1.** Anyone who can reach the miner over the network may be able to take full control of it. Do not install these releases on more miners. If you already run one, isolate it now. Changing passwords, including the `root` password, is not enough. [Read the security notice](../../SECURITY.md).

## Remote access

This applies to 1.2.0, 1.2.1 and 1.2.2-beta.1. The [security notice](../../SECURITY.md) says what to do.

- A diagnostic function in the web interface does not ask for a login.
- Several accounts with full rights have a default password, and SSH accepts it. There is also an extra vendor account.
- A developer SSH key is installed. The SSH server in these releases refused it in an offline test, but it should not be there.
- The dashboard password and the SSH passwords are separate. Changing one leaves the other as it was. Changing the `root` password leaves the other accounts, the developer key and the diagnostic function as they were.
- The web page uses plain HTTP, so others on the same network may be able to read the password.

- 1.2.0 comes with a mining pool account that is not yours. [Check your pool account](../../SECURITY.md#check-pool).

Tested steps for closing these on an existing miner are not available yet. Until then, isolate the miner.

## Temperature and fans

- The chip temperature in the dashboard is **not calibrated degrees**. The controller sends a coded number, and older software reads it the wrong way. Use it to compare one moment with another, not as a real temperature.
- If the temperature reading disappears, released versions can keep the last fan setting. A fix is in [pull request 64](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/64).
- The fans never stop completely. About 1,300 to 1,550 RPM is the lowest speed.
- If Linux hangs, nothing on the board is known to stop the ASIC.

## Stopping the miner

Stopping the mining program in 1.2.x does **not** stop the ASIC. It keeps running at about 100 W. The add-on in [`src/standby`](../../src/standby/README.md) really stops it. Otherwise switch off the power.

## Telemetry

- Voltage and power readings are optional and may be missing or old on some boards.
- A displayed voltage can be a setting, a command or a reading. The label says which.
- The debug serial reading needs a hardware modification and a software setting.

## Support

- Experimental profiles are not part of the supported setup.
- Uploading your own G22 firmware needs a matching manifest. It is at your own risk.
- The old LuCI pages are still installed. The dashboard and admin page are the supported interface.
