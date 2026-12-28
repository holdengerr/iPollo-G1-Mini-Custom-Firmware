# Known limitations

## Remote access

This applies to 1.2.0, 1.2.1 and 1.2.2-beta.1.

- The SSH `root` account has the password `admin`. The password change on the admin page affects **only the web page**.
- A developer SSH key is installed for `root`.
- The web page uses plain HTTP.

Keep the miner on a trusted network and never forward its ports to the internet. To close SSH access, log in over SSH and run these commands. They have not been tested on a miner. Keep an SD card with a working image at hand.

```sh
passwd root
rm -f /etc/dropbear/authorized_keys /root/.ssh/authorized_keys
```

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
